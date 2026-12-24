// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/nova/nova_link.h"

#include "orbislink/common/log.h"

#include <nova/client.hpp>
#include <nova/protocol/envelope.hpp>

#include <algorithm>
#include <chrono>
#include <future>

namespace orbislink {

namespace {

template <typename T>
NovaLinkResult failure(const nova::Result<T> &result)
{
	NovaLinkResult out;
	out.code = std::string(nova::protocol::to_string(result.code()));
	out.kind = provider::novaErrorKind(out.code);
	out.message = result.error().message;
	const auto wait = result.error().details.find("retry_after_ms");
	if(wait != result.error().details.end() && wait->is_number_integer())
		// The longest a Bridge has to ask for: what is left of a pending pairing (PROTOCOL.md 4.2).
		out.retryAfterMs = std::clamp<int64_t>(wait->template get<int64_t>(), 0, 120000);
	return out;
}

NovaLinkResult failure(const std::string &code, const std::string &message)
{
	NovaLinkResult out;
	out.code = code;
	out.kind = provider::novaErrorKind(code);
	out.message = message;
	return out;
}

NovaLinkResult success()
{
	NovaLinkResult out;
	out.ok = true;
	return out;
}

// Waits for a future within the time box; the client's own deadline also
// applies, this only keeps a stuck connection from holding the caller.
template <typename T>
nova::Result<T> await(nova::Future<T> future, int timeoutMs)
{
	if(future.wait_for(std::chrono::milliseconds(timeoutMs + 1000)) != std::future_status::ready)
		return nova::make_error(nova::ErrorCode::DeadlineExceeded, "no answer in time");
	return future.get();
}

nova::ConnectionOptions options(const std::string &host, uint16_t port, int timeoutMs)
{
	nova::ConnectionOptions options;
	options.endpoint.host = host;
	options.endpoint.port = port;
	options.client_kind = nova::ClientKind::Desktop;
	options.client_name = "OrbisLink";
	options.connect_timeout = std::chrono::milliseconds(timeoutMs);
	options.request_timeout = std::chrono::milliseconds(timeoutMs);
	options.reconnect.enabled = false; // one-off exchanges: nothing to resume
	return options;
}

} // namespace

struct NovaLink::Impl
{
	std::unique_ptr<nova::Client> client;
	std::string host;
	std::string clientName;
	nova::PairingTicket ticket;
	int timeoutMs = 5000;
	bool pairing = false;
};

NovaLink::NovaLink() : impl_(std::make_unique<Impl>()) {}

NovaLink::~NovaLink() { close(); }

void NovaLink::close()
{
	if(impl_->client)
		impl_->client->disconnect();
	impl_->client.reset();
	impl_->pairing = false;
}

bool NovaLink::pairing() const { return impl_->pairing; }

bool NovaLink::codeOnScreen() const { return impl_->pairing && impl_->ticket.code_shown_on == "screen"; }

NovaLinkResult NovaLink::beginPairing(const std::string &host, uint16_t port, const std::string &clientName,
	int timeoutMs, bool notices)
{
	close();
	impl_->client = std::make_unique<nova::Client>();
	nova::ConnectionOptions connection = options(host, port, timeoutMs);
	connection.client_name = clientName;
	const nova::Result<void> connected = impl_->client->connect(connection);
	if(!connected)
	{
		NovaLinkResult out = failure(std::string(nova::protocol::to_string(connected.code())), connected.error().message);
		close();
		return out;
	}
	// Naming scopes replaces the default set (PROTOCOL.md §4.1): all of it goes along.
	nova::ScopeSet scopes = nova::protocol::default_scopes(nova::ClientKind::Desktop);
	if(notices)
		scopes.add(nova::Scope::NotifyConsole);
	const nova::Result<nova::PairingTicket> ticket =
		await(impl_->client->pair_begin(clientName, nova::ClientKind::Desktop, scopes), timeoutMs);
	if(!ticket)
	{
		NovaLinkResult out = failure(ticket);
		close();
		return out;
	}
	impl_->ticket = ticket.value();
	impl_->host = host;
	impl_->clientName = clientName;
	impl_->timeoutMs = timeoutMs;
	impl_->pairing = true;
	logInfo("NOVA Bridge: pairing started with " + host + ":" + std::to_string(port)
		+ (codeOnScreen() ? "; the code is on the console's screen." : "; the NOVA Runtime prints a code."));
	return success();
}

NovaLinkResult NovaLink::completePairing(const std::string &code, NovaDeviceCredential *out)
{
	if(!impl_->pairing || !impl_->client)
		return failure("CONFLICT", "no pairing in progress");
	const nova::Result<nova::PairingResult> paired =
		await(impl_->client->pair_complete(impl_->ticket, code), impl_->timeoutMs);
	if(!paired)
	{
		// A wrong code leaves the pairing open on the console (3 tries), and
		// so does a request to wait; anything else ends it.
		if(paired.code() != nova::ErrorCode::Unauthenticated && paired.code() != nova::ErrorCode::RateLimited)
			close();
		return failure(paired);
	}
	if(out)
	{
		out->address = impl_->host;
		out->deviceId = paired->credentials.device_id;
		out->deviceSecret = paired->credentials.device_secret;
		out->clientName = impl_->clientName;
		out->grantedScopes = paired->granted_scopes.to_strings();
	}
	logInfo("NOVA Bridge: paired with " + impl_->host + " as device " + paired->credentials.device_id + ".");
	close();
	return success();
}

NovaLinkResult NovaLink::login(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	NovaSessionInfo *out, int timeoutMs)
{
	const NovaLinkResult result = open(host, port, credential, out, timeoutMs);
	close();
	return result;
}

NovaLinkResult NovaLink::open(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	NovaSessionInfo *out, int timeoutMs)
{
	close();
	impl_->client = std::make_unique<nova::Client>();
	nova::ConnectionOptions connection = options(host, port, timeoutMs);
	connection.credentials = nova::DeviceCredentials { credential.deviceId, credential.deviceSecret };
	if(!credential.clientName.empty())
		connection.client_name = credential.clientName;
	// connect() logs in when credentials are given.
	const nova::Result<void> connected = impl_->client->connect(connection);
	if(!connected)
	{
		NovaLinkResult result = failure(connected);
		close();
		return result;
	}
	NovaSessionInfo session;
	if(const std::optional<nova::ServerHello> hello = impl_->client->hello())
	{
		session.bridgeVersion = hello->bridge_version;
		session.identity.helloProvider = hello->provider;
	}
	// Who answered, for the check after every login (PROVIDER.md §6.5).
	bool infoUsable = false;
	for(const nova::Capability &capability : impl_->client->capabilities())
		infoUsable = infoUsable
			|| (capability.id == "system.info" && capability.supported && capability.available && capability.granted);
	if(infoUsable)
	{
		const nova::Result<nova::SystemInfo> info = await(impl_->client->system().get_info(), timeoutMs);
		if(!info)
		{
			NovaLinkResult result = failure(info);
			close();
			return result;
		}
		session.identity.protocolMajor = provider::novaVersionMajor(info->protocol_version);
		if(!info->provider || info->provider->id.empty() || session.identity.protocolMajor == 0)
		{
			close();
			return failure("PROTOCOL_ERROR", "system.getInfo did not say its provider and protocol version");
		}
		session.identity.infoProvider = info->provider->id;
	}
	if(out)
	{
		*out = session;
		out->grantedScopes = impl_->client->granted_scopes().to_strings();
		for(const nova::Capability &capability : impl_->client->capabilities())
		{
			NovaCapability row;
			row.id = capability.id;
			row.supported = capability.supported;
			row.available = capability.available;
			row.granted = capability.granted;
			if(capability.permission_required)
				row.permission = std::string(nova::protocol::to_string(*capability.permission_required));
			row.limitations = capability.limitations;
			out->capabilities.push_back(std::move(row));
		}
	}
	return success();
}

NovaLinkResult NovaLink::openFor(const char *capability, const std::string &host, uint16_t port,
	const NovaDeviceCredential &credential, const provider::NovaIdentity &known, int timeoutMs)
{
	NovaSessionInfo session;
	NovaLinkResult opened = open(host, port, credential, &session, timeoutMs);
	if(!opened.ok)
		return opened;
	const std::string change = known.helloProvider.empty() ? std::string()
														   : provider::novaIdentityChange(known, session.identity);
	if(!change.empty())
		return failure("PROTOCOL_ERROR", "another provider answers: " + change);
	for(const NovaCapability &offered : session.capabilities)
		if(offered.id == capability && offered.usable())
			return opened;
	return failure("CAPABILITY_UNSUPPORTED", std::string(capability) + " is not offered to this PC");
}

NovaLinkResult NovaLink::readDisks(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	const provider::NovaIdentity &known, std::vector<NovaDisk> *out, int timeoutMs)
{
	out->clear();
	NovaLinkResult result = success();
	if(!impl_->client || impl_->client->state() != nova::ConnectionState::Authenticated)
		result = openFor("storage.space", host, port, credential, known, timeoutMs);
	if(result.ok)
	{
		// All at once: a drive that hangs costs its own 2 s, not every other disk's.
		std::vector<nova::Future<nova::DiskSpace>> answers;
		for(const std::string_view disk : nova::protocol::kDiskNames)
			answers.push_back(impl_->client->storage().get_space(std::string(disk)));
		// The connection's failures, not a disk's: none of the answers still due will come.
		const auto lost = [](nova::ErrorCode code) {
			return code == nova::ErrorCode::TransportError || code == nova::ErrorCode::SessionExpired;
		};
		NovaLinkResult late = success();
		bool answered = false;
		for(size_t i = 0; i < answers.size(); ++i)
		{
			NovaDisk disk;
			disk.name = std::string(nova::protocol::kDiskNames[i]);
			const nova::Result<nova::DiskSpace> space = await(std::move(answers[i]), timeoutMs);
			if(space && space->available)
			{
				disk.state = NovaDisk::State::Space;
				disk.freeBytes = static_cast<int64_t>(*space->free_bytes);
				disk.totalBytes = static_cast<int64_t>(*space->total_bytes);
			}
			else if(space)
				disk.state = NovaDisk::State::Absent;
			else
			{
				disk.error = space.error().message;
				NovaLinkResult &whole = lost(space.code()) ? result : late;
				if(whole.ok)
					whole = failure(space);
			}
			answered = answered || space || !(lost(space.code()) || space.code() == nova::ErrorCode::DeadlineExceeded);
			out->push_back(disk);
		}
		if(!answered)
		{
			out->clear();
			if(result.ok)
				result = late;
		}
	}
	if(!result.ok)
		close();
	return result;
}

NovaLinkResult NovaLink::readLog(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	const provider::NovaIdentity &known, size_t most, std::vector<NovaLogLine> *out, int timeoutMs)
{
	out->clear();
	NovaLinkResult result = openFor("diagnostics", host, port, credential, known, timeoutMs);
	// Pages go from the oldest line on. NOVA keeps 2000 lines: ten pages, and room for what arrives meanwhile.
	nova::PageRequest page;
	page.limit = 200;
	for(int pages = 0; result.ok && pages < 12; ++pages)
	{
		const nova::Result<nova::Page<nova::LogEntry>> got = await(impl_->client->diagnostics().get_logs(page), timeoutMs);
		if(!got)
		{
			result = failure(got);
			break;
		}
		for(const nova::LogEntry &entry : got->items)
			out->push_back({ entry.ts, entry.level, entry.source, entry.message });
		if(out->size() > most)
			out->erase(out->begin(), out->end() - static_cast<std::ptrdiff_t>(most));
		if(!got->next_cursor)
			break;
		page.cursor = got->next_cursor;
	}
	close();
	return result;
}

const char *novaNoticeText(NovaNotice notice, bool portuguese)
{
	switch(notice)
	{
	case NovaNotice::TransferFinished: return portuguese ? "Transferência terminada." : "Transfer finished.";
	case NovaNotice::InstallFinished: return portuguese ? "Instalação terminada." : "Install finished.";
	case NovaNotice::Test: break;
	}
	return portuguese ? "Aviso de teste." : "Test notice.";
}

NovaLinkResult NovaLink::sendNotice(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	const provider::NovaIdentity &known, NovaNotice notice, bool portuguese, int timeoutMs)
{
	NovaLinkResult result = openFor("console.notify", host, port, credential, known, timeoutMs);
	if(result.ok)
	{
		const nova::Result<nlohmann::json> sent = await(
			impl_->client->call("console.notify", { { "text", novaNoticeText(notice, portuguese) } }), timeoutMs);
		if(!sent)
			result = failure(sent);
	}
	close();
	return result;
}

} // namespace orbislink
