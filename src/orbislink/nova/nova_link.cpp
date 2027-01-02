// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/nova/nova_link.h"

#include "orbislink/common/log.h"

#include <nova/client.hpp>
#include <nova/protocol/envelope.hpp>

#include <algorithm>
#include <chrono>
#include <future>
#include <map>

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
		// The longest a Bridge has to ask for: what is left of another device's registration PIN (PROTOCOL.md 10.8).
		out.retryAfterMs = std::clamp<int64_t>(wait->template get<int64_t>(), 0, nova::protocol::kMaxRegisterSeconds * 1000);
	const auto console = result.error().details.find("console_code");
	if(console != result.error().details.end() && console->is_string())
	{
		const std::string code = console->template get<std::string>();
		if(code.size() == 10 && code.rfind("0x", 0) == 0 && code.find_first_not_of("0123456789ABCDEF", 2) == std::string::npos)
			out.consoleCode = code;
	}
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
	uint16_t port = 0; // open()'s, as deviceId is
	std::string deviceId;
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
	int timeoutMs, bool notices, bool remotePlay, bool control)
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
	if(remotePlay)
		scopes.add(nova::Scope::PairRemotePlay);
	if(control)
	{
		scopes.add(nova::Scope::ManagePower);
		scopes.add(nova::Scope::ManageInstalls);
	}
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
	NovaSessionInfo *out, int timeoutMs, bool stay)
{
	const NovaLinkResult result = open(host, port, credential, out, timeoutMs);
	if(!stay || !result.ok)
		close();
	return result;
}

NovaLinkResult NovaLink::open(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	NovaSessionInfo *out, int timeoutMs)
{
	close();
	impl_->client = std::make_unique<nova::Client>();
	impl_->host = host;
	impl_->port = port;
	impl_->deviceId = credential.deviceId;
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
	if(!capability)
		return opened;
	for(const NovaCapability &offered : session.capabilities)
		if(offered.id == capability && offered.usable())
			return opened;
	return failure("CAPABILITY_UNSUPPORTED", std::string(capability) + " is not offered to this PC");
}

bool NovaLink::loggedIn() const
{
	return impl_->client && impl_->client->state() == nova::ConnectionState::Authenticated;
}

bool NovaLink::loggedInTo(const std::string &host, uint16_t port, const NovaDeviceCredential &credential) const
{
	return loggedIn() && impl_->host == host && impl_->port == port && impl_->deviceId == credential.deviceId;
}

NovaLinkResult NovaLink::stayFor(const char *capability, const std::string &host, uint16_t port,
	const NovaDeviceCredential &credential, const provider::NovaIdentity &known, int timeoutMs)
{
	if(loggedInTo(host, port, credential))
		return success();
	NovaLinkResult opened = openFor(capability, host, port, credential, known, timeoutMs);
	if(!opened.ok)
		close();
	return opened;
}

// The connection's failures, not the answer's.
static bool lost(nova::ErrorCode code)
{
	return code == nova::ErrorCode::TransportError || code == nova::ErrorCode::SessionExpired;
}

NovaLinkResult NovaLink::readDisks(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	const provider::NovaIdentity &known, std::vector<NovaDisk> *out, int timeoutMs)
{
	out->clear();
	NovaLinkResult result = success();
	if(!loggedInTo(host, port, credential))
		result = openFor("storage.space", host, port, credential, known, timeoutMs);
	if(result.ok)
	{
		// All at once: a drive that hangs costs its own 2 s, not every other disk's.
		std::vector<nova::Future<nova::DiskSpace>> answers;
		for(const std::string_view disk : nova::protocol::kDiskNames)
			answers.push_back(impl_->client->storage().get_space(std::string(disk)));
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
				NovaLinkResult &whole = lost(space.code()) ? result : late; // none of the answers still due will come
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

NovaLinkResult NovaLink::readSensors(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	const provider::NovaIdentity &known, NovaReadings *out, int timeoutMs)
{
	out->clear();
	if(const NovaLinkResult opened = stayFor("telemetry.metrics", host, port, credential, known, timeoutMs); !opened.ok)
		return opened;
	const nova::Result<std::vector<nova::Metric>> told = await(impl_->client->telemetry().get_metrics(), timeoutMs);
	if(!told)
	{
		if(lost(told.code()))
			close();
		return failure(told);
	}
	struct Known
	{
		const char *id, *unit;
		double least, most;
	};
	static const Known kReadings[] = { { "cpu.temperature", "celsius", 1, 125 }, { "soc.temperature", "celsius", 1, 125 },
		{ "cpu.load", "ratio", 0, 1 }, { "fan.duty", "ratio", 0, 1 }, { "memory.used", "bytes", 0, 1e13 },
		{ "memory.total", "bytes", 1, 1e13 }, { "system.uptime", "seconds", 0, 1e9 } };
	for(const nova::Metric &metric : *told)
		for(const Known &reading : kReadings)
			if(metric.id == reading.id && metric.unit == reading.unit && metric.quality == "measured" && metric.value
				&& *metric.value >= reading.least && *metric.value <= reading.most)
				(*out)[metric.id] = *metric.value;
	return success();
}

std::vector<std::string> NovaEnablers::running() const
{
	std::vector<std::string> names;
	for(const auto &[name, runs] : enablers)
		if(runs == Runs::Yes)
			names.push_back(name);
	return names;
}

NovaLinkResult NovaLink::readEnablers(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	const provider::NovaIdentity &known, NovaEnablers *out, int timeoutMs)
{
	*out = NovaEnablers();
	NovaLinkResult result = success();
	if(!loggedInTo(host, port, credential))
		result = openFor("system.enablers", host, port, credential, known, timeoutMs);
	if(result.ok)
	{
		const nova::Result<nova::Enablers> told = await(impl_->client->system().get_enablers(), timeoutMs);
		if(told)
		{
			const auto runs = [](nova::protocol::Runs said) {
				return said == nova::protocol::Runs::Yes ? NovaEnablers::Runs::Yes
					: said == nova::protocol::Runs::No   ? NovaEnablers::Runs::No
											   : NovaEnablers::Runs::Unknown;
			};
			for(const auto &[id, name] : { std::pair { "nexhen", "nexHEN" }, { "etahen", "etaHEN" }, { "onionhen", "OnionHEN" },
					{ "hyperhen", "HyperHEN" }, { "goldhen", "GoldHEN" } })
				out->enablers[name] = runs(told->running(id));
			out->kstuff = runs(told->kstuff);
			out->toolbox = runs(told->toolbox);
		}
		else
			result = failure(told);
	}
	if(!result.ok)
		close();
	return result;
}

NovaLinkResult NovaLink::power(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	const provider::NovaIdentity &known, NovaPower what, int timeoutMs)
{
	const bool restart = what == NovaPower::Restart;
	NovaLinkResult result = openFor(restart ? "power.restart" : "power.off", host, port, credential, known, timeoutMs);
	if(result.ok)
	{
		const nova::Result<std::uint32_t> asked =
			await(restart ? impl_->client->power().restart() : impl_->client->power().turn_off(), timeoutMs);
		if(!asked)
			result = failure(asked);
	}
	close();
	return result;
}

bool novaPlaceOf(const std::string &path, std::string *place, std::string *under)
{
	for(const auto &[name, folder] : { std::pair { "pkg", "/data/pkg/" }, { "orbislink", "/data/orbislink/staging/" } })
	{
		// What a console's FTP server calls /data is /user/data to the rest of a PS5.
		const std::string plain = path.rfind("/user/data/", 0) == 0 ? path.substr(5) : path;
		if(plain.rfind(folder, 0) != 0 || !nova::protocol::is_valid_install_path(plain.substr(std::string(folder).size())))
			continue;
		*place = name;
		*under = plain.substr(std::string(folder).size());
		return true;
	}
	return false;
}

NovaLinkResult NovaLink::installs(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	const provider::NovaIdentity &known, NovaQueueAction action, const std::string &id, NovaInstalls *out, int timeoutMs)
{
	if(out)
		*out = NovaInstalls();
	if(const NovaLinkResult opened = stayFor("installs.queue", host, port, credential, known, timeoutMs); !opened.ok)
		return opened;
	nova::InstallsApi queue = impl_->client->installs();
	const auto ended = [this](const auto &answer) {
		if(answer)
			return success();
		if(lost(answer.code()))
			close();
		return failure(answer);
	};
	NovaLinkResult done = success();
	switch(action)
	{
		case NovaQueueAction::List: break;
		case NovaQueueAction::Cancel: done = ended(await(queue.cancel(id), timeoutMs)); break;
		case NovaQueueAction::Pause: done = ended(await(queue.pause(), timeoutMs)); break;
		case NovaQueueAction::Resume: done = ended(await(queue.resume(), timeoutMs)); break;
		case NovaQueueAction::Clear: done = ended(await(queue.clear(), timeoutMs)); break;
	}
	if(!done.ok || !out)
		return done;
	const nova::Result<nova::InstallQueue> told = await(queue.list(), timeoutMs);
	if(!told)
		return ended(told);
	out->paused = told->paused;
	for(const nova::Install &entry : told->installs)
	{
		NovaInstall row;
		row.id = entry.install_id;
		row.place = entry.place;
		row.path = entry.path;
		row.size = static_cast<int64_t>(entry.size);
		row.contentId = entry.content_id;
		row.title = entry.title;
		row.state = entry.state == "installing" ? NovaInstall::State::Installing
			: entry.state == "installed"        ? NovaInstall::State::Installed
			: entry.state == "failed"           ? NovaInstall::State::Failed
			: entry.state == "cancelled"        ? NovaInstall::State::Cancelled
			: entry.state == "waiting"          ? NovaInstall::State::Waiting
												: NovaInstall::State::Handed;
		row.progress = entry.progress.value_or(-1);
		row.reason = entry.reason;
		row.consoleCode = static_cast<uint32_t>(std::strtoul(entry.console_code.c_str(), nullptr, 16));
		row.addedBy = entry.added_by;
		out->rows.push_back(std::move(row));
	}
	return done;
}

NovaLinkResult NovaLink::addInstall(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	const provider::NovaIdentity &known, const NovaInstall &package, std::string *id, int timeoutMs)
{
	if(const NovaLinkResult opened = stayFor("installs.queue", host, port, credential, known, timeoutMs); !opened.ok)
		return opened;
	nova::InstallRequest request;
	request.place = package.place;
	request.path = package.path;
	request.size = static_cast<std::uint64_t>(package.size);
	request.content_id = package.contentId;
	request.title = package.title;
	const nova::Result<nova::Install> added = await(impl_->client->installs().add(request), timeoutMs);
	if(!added)
	{
		if(lost(added.code()))
			close();
		return failure(added);
	}
	*id = added->install_id;
	return success();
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

NovaRemotePlayOutcome novaRemotePlayOutcome(const NovaLinkResult &result)
{
	if(result.ok)
		return NovaRemotePlayOutcome::Done;
	static const std::map<std::string, NovaRemotePlayOutcome> outcomes = {
		{ "METHOD_NOT_FOUND", NovaRemotePlayOutcome::Missing },
		{ "CAPABILITY_UNSUPPORTED", NovaRemotePlayOutcome::Off },
		{ "PERMISSION_DENIED", NovaRemotePlayOutcome::NotAllowed },
		{ "UNAUTHENTICATED", NovaRemotePlayOutcome::NotPaired },
		{ "CAPABILITY_UNAVAILABLE", NovaRemotePlayOutcome::Unavailable },
		{ "CONFLICT", NovaRemotePlayOutcome::Busy },
		{ "RATE_LIMITED", NovaRemotePlayOutcome::Wait },
		{ "BACKEND_ERROR", NovaRemotePlayOutcome::Refused },
		{ "NOT_FOUND", NovaRemotePlayOutcome::Ended },
		{ "TRANSPORT_ERROR", NovaRemotePlayOutcome::Network },
		{ "DEADLINE_EXCEEDED", NovaRemotePlayOutcome::Network },
		{ "SESSION_EXPIRED", NovaRemotePlayOutcome::Network },
		{ "CANCELLED", NovaRemotePlayOutcome::Network },
	};
	const auto found = outcomes.find(result.code);
	return found == outcomes.end() ? NovaRemotePlayOutcome::Failed : found->second;
}

NovaLinkResult NovaLink::remotePlayUsers(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	const provider::NovaIdentity &known, std::vector<NovaRemotePlayUser> *out, int timeoutMs)
{
	out->clear();
	NovaLinkResult result = success();
	if(!loggedInTo(host, port, credential))
		result = openFor(nullptr, host, port, credential, known, timeoutMs);
	if(result.ok)
	{
		const nova::Result<std::vector<nova::RemotePlayUser>> users = await(impl_->client->remoteplay().users(), timeoutMs);
		if(!users)
			result = failure(users);
		else
		{
			out->reserve(users.value().size()); // filled in place: a move leaves the account id behind, where nobody wipes it
			for(const nova::RemotePlayUser &user : users.value())
			{
				NovaRemotePlayUser &row = out->emplace_back();
				row.userId = user.user_id;
				row.name = nova::protocol::display_safe(user.name);
				row.account = user.account_id ? NovaRemotePlayUser::Account::Known
					: user.no_account         ? NovaRemotePlayUser::Account::None
											  : NovaRemotePlayUser::Account::NotSaid;
				if(user.account_id)
					row.accountId = *user.account_id;
				row.foreground = user.foreground;
			}
		}
	}
	if(!result.ok)
		close();
	return result;
}

NovaLinkResult NovaLink::beginRegistration(const std::string &host, uint16_t port, const NovaDeviceCredential &credential,
	const provider::NovaIdentity &known, NovaRegistrationPin *out, int timeoutMs)
{
	*out = NovaRegistrationPin();
	NovaLinkResult result = success();
	if(!loggedInTo(host, port, credential))
		result = openFor(nullptr, host, port, credential, known, timeoutMs);
	if(result.ok)
	{
		const nova::Result<nova::RemotePlayPin> begun = await(impl_->client->remoteplay().register_begin(), timeoutMs);
		if(begun)
			*out = { begun->pin, static_cast<int>(begun->expires_in_s) };
		else
			result = failure(begun);
	}
	if(!result.ok)
		close(); // a PIN made after the answer was given up ends with the session
	return result;
}

NovaLinkResult NovaLink::endRegistration(std::optional<bool> *registered, int timeoutMs)
{
	registered->reset();
	NovaLinkResult result = failure("TRANSPORT_ERROR", "not connected: the PIN ended with its connection");
	if(loggedIn())
	{
		const nova::Result<std::optional<bool>> ended = await(impl_->client->remoteplay().register_end(), timeoutMs);
		result = ended ? success() : failure(ended);
		if(ended)
			*registered = ended.value();
	}
	close();
	return result;
}

} // namespace orbislink
