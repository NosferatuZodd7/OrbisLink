// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/stream/registration.h"

#include "orbislink/common/log.h"
#include "orbislink/common/tr.h"
#include "orbislink/stream/chiaki_log_bridge.h"
#include "orbislink/stream/credentials.h"
#include "orbislink/stream/stream_trace.h"

#include <chiaki/regist.h>
#include <chiaki/session.h>

#include <atomic>
#include <cstring>
#include <mutex>

namespace orbislink {

struct StreamRegistration::Impl
{
	std::mutex mutex;
	ChiakiRegist regist {};
	std::atomic<bool> running { false };
	bool started = false;
	bool typed = true;
	std::string host;
	Finished finished;

	~Impl()
	{
		if(started)
		{
			chiaki_regist_stop(&regist);
			chiaki_regist_fini(&regist);
		}
	}
};

namespace {

void writeOver(void *data, size_t size)
{
	volatile unsigned char *at = static_cast<unsigned char *>(data); // volatile: the compiler may not leave it out
	for(size_t i = 0; i < size; ++i)
		at[i] = 0;
}

StreamCredentials fromChiaki(const ChiakiRegisteredHost *host)
{
	StreamCredentials credentials;
	if(!host)
		return credentials;
	credentials.nickname = std::string(host->server_nickname,
		strnlen(host->server_nickname, sizeof(host->server_nickname)));
	credentials.registKey = std::string(host->rp_regist_key,
		strnlen(host->rp_regist_key, sizeof(host->rp_regist_key)));
	credentials.rpKeyHex = bytesToHex(host->rp_key, sizeof(host->rp_key));
	credentials.rpKeyType = host->rp_key_type;
	credentials.target = static_cast<int>(host->target);
	credentials.ps5 = chiaki_target_is_ps5(host->target);
	credentials.hostId = bytesToHex(host->server_mac, sizeof(host->server_mac));
	credentials.valid = !credentials.registKey.empty();
	return credentials;
}

// What the console said when refusing, in two versions: short for the
// diagnostics, full for whoever is registering.
struct Refusal
{
	std::string diagnostics;
	std::string message;
};

// With a PIN that NOVA asked for: no screen to open, no PIN to type. "" for what is said the same.
std::string withNoPinTyped(const ConsoleReply &reply)
{
	switch(reply.reason)
	{
		case CHIAKI_RP_APPLICATION_REASON_INVALID_PSN_ID:
			return QT_TRANSLATE_NOOP("Messages", "The console did not take that user's PSN account. Choose the user in front on "
				"the TV, then try again.");
		case CHIAKI_RP_APPLICATION_REASON_REGIST_FAILED:
			return QT_TRANSLATE_NOOP("Messages", "The console refused the PIN it gave. Try again: it gives a new one.");
		case CHIAKI_RP_APPLICATION_REASON_IN_USE:
		case CHIAKI_RP_APPLICATION_REASON_CRASH:
		case CHIAKI_RP_APPLICATION_REASON_RP_VERSION:
			return {};
		default:
			break;
	}
	if(reply.answered)
		return QT_TRANSLATE_NOOP("Messages", "The console answered, but did not complete the registration. Try again: it gives a "
			"new PIN.") + reply.code();
	if(reply.reached)
		return QT_TRANSLATE_NOOP("Messages", "The console was not waiting for a registration. Check that Remote Play is turned on "
			"in its settings, then try again.");
	return QT_TRANSLATE_NOOP("Messages", "The console did not answer. Check that it is on and on the same network as this PC, then "
		"try again.");
}

Refusal explainRefusal(const ConsoleReply &reply)
{
	switch(reply.reason)
	{
		case CHIAKI_RP_APPLICATION_REASON_INVALID_PSN_ID:
			return { "the console did not recognise the Account ID (0x80108b02)",
				QT_TRANSLATE_NOOP("Messages", "The console did not recognise the Account ID. It must belong "
					"to the PSN account you used to request the PIN on the "
					"console (each user has their own), not the PSN user name.") };
		case CHIAKI_RP_APPLICATION_REASON_REGIST_FAILED:
			return { "the console rejected the PIN (0x80108b09)",
				QT_TRANSLATE_NOOP("Messages", "The console rejected the PIN. Request a new one on the "
					"console — it is only valid for a few minutes — and type it "
					"again.") };
		case CHIAKI_RP_APPLICATION_REASON_IN_USE:
			return { "the console's Remote Play is already in use (0x80108b10)",
				QT_TRANSLATE_NOOP("Messages", "The console's Remote Play is already in use by another "
					"device. Close that session and try again.") };
		case CHIAKI_RP_APPLICATION_REASON_CRASH:
			return { "the console's Remote Play crashed (0x80108b15)",
				QT_TRANSLATE_NOOP("Messages", "The console's Remote Play crashed. Restart the console and "
					"try again.") };
		case CHIAKI_RP_APPLICATION_REASON_RP_VERSION:
			return { "incompatible Remote Play version (0x80108b11)",
				QT_TRANSLATE_NOOP("Messages", "The console did not accept the Remote Play version. Update "
					"the console system software and try again.") };
		default:
			break;
	}
	if(!reply.answered && reply.reached)
		return { "the console refused the registration's search",
			QT_TRANSLATE_NOOP("Messages", "The console is not waiting for a registration. Open Link Device "
				"(PS5) or Add Device (PS4) on it and keep that screen open while registering. If it is open, "
				"check that the address is the console's.") };
	if(!reply.answered)
		return { "the console did not answer the registration",
			QT_TRANSLATE_NOOP("Messages", "The console did not answer. Check its address, that it is on and "
				"not in rest mode, that it is on the same network as this PC, and that it still shows the "
				"PIN (Link Device on a PS5, Add Device on a PS4).") };
	return { "the console answered, but did not complete the registration" + reply.code(),
		QT_TRANSLATE_NOOP("Messages", "The console answered, but did not complete the registration. Check "
			"the PIN (it is valid for a few minutes) and the PSN Account ID, and try again.") + reply.code() };
}

void registCallback(ChiakiRegistEvent *event, void *user)
{
	auto *impl = static_cast<StreamRegistration::Impl *>(user);
	StreamRegistration::Finished finished;
	{
		std::lock_guard<std::mutex> lock(impl->mutex);
		finished = impl->finished;
	}

	switch(event->type)
	{
		case CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS:
		{
			StreamCredentials credentials = fromChiaki(event->registered_host);
			impl->running.store(false);
			StreamTrace::instance().ok("console \"" + credentials.nickname + "\" registered, "
				"host-id " + credentials.hostId);
			if(finished)
				finished(true, credentials, std::string());
			break;
		}
		case CHIAKI_REGIST_EVENT_TYPE_FINISHED_CANCELED:
			impl->running.store(false);
			StreamTrace::instance().fail("registration cancelled");
			if(finished)
				finished(false, {}, QT_TRANSLATE_NOOP("Messages", "Registration cancelled."));
			break;
		case CHIAKI_REGIST_EVENT_TYPE_FINISHED_FAILED:
		default:
		{
			impl->running.store(false);
			const ConsoleReply reply = takeConsoleReply();
			Refusal refusal = explainRefusal(reply);
			if(const std::string other = impl->typed ? std::string() : withNoPinTyped(reply); !other.empty())
				refusal.message = other;
			StreamTrace::instance().fail(refusal.diagnostics);
			if(finished)
				finished(false, {}, refusal.message);
			break;
		}
	}
}

} // namespace

StreamRegistration::StreamRegistration() : impl_(std::make_unique<Impl>()) {}
StreamRegistration::~StreamRegistration() = default;

bool StreamRegistration::start(const Request &request, Finished finished, std::string *error)
{
	if(impl_->running.load())
	{
		if(error)
			*error = QT_TRANSLATE_NOOP("Messages", "A registration is already in progress.");
		return false;
	}
	if(request.address.empty())
	{
		if(error)
			*error = QT_TRANSLATE_NOOP("Messages", "The console's address is missing.");
		return false;
	}
	// The console PIN has 8 digits.
	if(request.pin == 0)
	{
		if(error)
			*error = QT_TRANSLATE_NOOP("Messages", "The PIN shown by the console under Add Device is "
				"missing.");
		return false;
	}

	unsigned char accountId[CHIAKI_PSN_ACCOUNT_ID_SIZE] {};
	std::string decodeError;
	if(!decodeAccountId(request.accountIdBase64, accountId, &decodeError))
	{
		if(error)
			*error = decodeError;
		return false;
	}

	// A previous attempt (a wrong PIN, say) has already finished, but its
	// thread, stop pipe and copied strings are only released by fini, which
	// joins: chiaki_regist_start would overwrite them.
	forget();

	{
		std::lock_guard<std::mutex> lock(impl_->mutex);
		impl_->finished = std::move(finished);
		impl_->host = request.address;
		impl_->typed = request.typed;
	}

	ChiakiRegistInfo info {};
	info.target = static_cast<ChiakiTarget>(request.target);
	info.host = impl_->host.c_str();
	info.broadcast = false;
	info.psn_online_id = nullptr; // PS4 >= 7.0 usa o Account ID
	std::memcpy(info.psn_account_id, accountId, sizeof(accountId));
	info.pin = request.pin;
	info.console_pin = 0;
	info.holepunch_info = nullptr;
	info.rudp = nullptr;

	StreamTrace::instance().step("registration",
		"target " + std::to_string(request.target) + ", " + std::to_string(request.pin > 0 ? 8 : 0)
			+ "-digit PIN, Account ID with "
			+ std::to_string(request.accountIdBase64.size()) + " characters");

	impl_->running.store(true);
	surviveDroppedConnections();
	const ChiakiErrorCode result =
		chiaki_regist_start(&impl_->regist, chiakiLog(), &info, registCallback, impl_.get());
	writeOver(&info, sizeof(info));
	writeOver(accountId, sizeof(accountId));
	if(result != CHIAKI_ERR_SUCCESS)
	{
		impl_->running.store(false);
		StreamTrace::instance().fail(std::string("chiaki_regist_start: ")
			+ chiaki_error_string(result));
		if(error)
			*error = chiaki_error_string(result);
		return false;
	}
	impl_->started = true;
	logInfo("Remote Play: registration started on " + request.address);
	return true;
}

void StreamRegistration::forget()
{
	if(impl_->running.load())
		return;
	if(impl_->started)
	{
		chiaki_regist_stop(&impl_->regist);
		chiaki_regist_fini(&impl_->regist); // joins its thread
		writeOver(&impl_->regist, sizeof(impl_->regist));
		impl_->started = false;
	}
	std::lock_guard<std::mutex> lock(impl_->mutex);
	impl_->finished = nullptr;
}

void StreamRegistration::cancel()
{
	if(!impl_->running.load())
		return;
	chiaki_regist_stop(&impl_->regist);
}

} // namespace orbislink
