//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <ice/FluxIceAgent.h>

#include <ice/FluxIce.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxVector.h>
#include <internal/util/sys/FluxString.h>

#include <sdp/FluxCandidate.h>
#include <rtc/FluxRtcSession.h>

#include <internal/util/sys/FluxTime.h>
#include <internal/util/sys/FluxThread.h>

#include <nlohmann/json.hpp>

#include <atomic>
#include <mutex>
#include <thread>

typedef struct {
	fluxbool responsed;

	FluxCandidate *localCandidate;
	FluxCandidate *remoteCandidate;
	char tid[13];
} FluxCandidatePair;

struct FluxIceAgentSession {
	std::atomic<bool> gather_isStart{false};
	std::atomic<bool> connect_isStart{false};
	std::atomic<bool> connect_isLoop{false};
	fluxbool isTurnAddPeer = fluxfalse;
	int32_t maxCheckTime = 30 * 1000; //ms
	int32_t foundation = 0;
	int32_t gatherTurnWaitTime = Flux_gatherTurn_WaitTime * 1000;

	std::thread gatherThread;
	std::thread connectThread;
	std::mutex connectMutex;

	void *iceSession = nullptr;

	fluxrtc::Vector<FluxCandidate*> local_candidates;
	fluxrtc::Vector<FluxCandidate*> remote_candidates;
	fluxrtc::Vector<FluxCandidatePair*> pair;
};

static int32_t flux_iceagent_getIndex(FluxIceAgentSession *session, fluxrtc::net::IpAddress *ip) {
	for (int32_t i = 0; i < session->remote_candidates.size(); i++) {
		FluxCandidate *cand = session->remote_candidates[i];
		if (cand && (cand->address).equalsEndpoint(*(ip))) {
			return i;
		}
	}
	return -1;
}

static int32_t flux_turn_addpeer(FluxIceAgentSession *session,fluxrtc::net::IpAddress *address){
	FluxIceSession *iceSession = (FluxIceSession*) session->iceSession;
	int32_t turnid = session->remote_candidates.size() - 1;
	if(turnid<0)
		return 1;
	if (session->isTurnAddPeer && iceSession->turnconn && iceSession->turnconn->isAllocated()) {
		iceSession->turnconn->addPeer(turnid, iceSession->receive, address);
	}
	return Flux_Ok;

}

static int32_t flux_iceagent_addRemoteCandidate(void *psession,
		char *candidateStr) {

	int32_t err = Flux_Ok;
	FluxIceAgentSession *session = (FluxIceAgentSession*) psession;
	FluxIceSession *iceSession = NULL;
	FluxRtcSession *rtcSession = NULL;
	FluxCandidate *candidate = NULL;

	if (psession == NULL || candidateStr == NULL)
		return ERROR_RTC_ICE;
	iceSession = (FluxIceSession*) session->iceSession;
	rtcSession = (FluxRtcSession*) iceSession->rtcSession;

	const auto parsed = nlohmann::json::parse(candidateStr, nullptr, false);
	if (parsed.is_discarded() || !parsed.is_object()) {
		fluxrtc::log::error("read remote candidate str json error!\n%s", candidateStr);
		return ERROR_RTC_ICE;
	}
	const auto it = parsed.find("candidate");
	if (it == parsed.end() || !it->is_string()) {
		return ERROR_RTC_ICE;
	}
	const std::string& candValue = it->get_ref<const std::string&>();

	candidate = (FluxCandidate*) std::calloc(sizeof(FluxCandidate), 1);

	fluxrtc::log::trace("\n add remote candidate:%s", candValue.c_str());
	if ((err = candidate->parse(candValue, rtcSession->context.peerInfo->familyType)) != Flux_Ok) {
		std::free(candidate);
		return err;
	}

	{
		std::lock_guard<std::mutex> lock(session->connectMutex);
		if (flux_iceagent_getIndex(session, &candidate->address) == -1) {

			session->remote_candidates.push(candidate);
			flux_turn_addpeer(session,&candidate->address);

			FluxCandidatePair *pair = (FluxCandidatePair*) std::calloc(
					sizeof(FluxCandidatePair), 1);

			pair->remoteCandidate = candidate;
			fluxrtc::str::fillRandomAlphaNum(pair->tid, 12);
			session->pair.push(pair);
		} else {
			std::free(candidate);
			candidate = nullptr;
		}
	}

	return Flux_Ok;
}

static int32_t flux_iceagent_addRemoteSdpCandidate(void *psession,
		FluxCandidate *pCandidate) {
	int32_t err = Flux_Ok;
	FluxIceAgentSession *session = (FluxIceAgentSession*) psession;
	if (psession == NULL || pCandidate == NULL)
		return ERROR_RTC_ICE;

	if (flux_iceagent_getIndex(session, &pCandidate->address) == -1) {
		FluxCandidate *candidate = (FluxCandidate*) std::calloc(
				sizeof(FluxCandidate), 1);
		std::memcpy((char*) candidate, (char*) pCandidate,
				sizeof(FluxCandidate));
		session->remote_candidates.push(candidate);
		FluxCandidatePair *pair = (FluxCandidatePair*) std::calloc(
				sizeof(FluxCandidatePair), 1);
		pair->remoteCandidate = candidate;
		fluxrtc::str::fillRandomAlphaNum(pair->tid, 12);
		session->pair.push(pair);
	}
	return err;
}

static int32_t flux_iceagent_addRemoteCandidate2(void *psession,
		fluxrtc::net::IpAddress *ip) {

	int32_t err = Flux_Ok;
	FluxIceAgentSession *session = (FluxIceAgentSession*) psession;
	FluxIceSession *iceSession = NULL;
	FluxRtcSession *rtcSession = NULL;
	FluxCandidate *candidate = NULL;
	FluxCandidatePair *pair = NULL;
	if (psession == NULL || ip == NULL)
			return ERROR_RTC_ICE;

	iceSession = (FluxIceSession*) session->iceSession;
	rtcSession = (FluxRtcSession*) iceSession->rtcSession;

	if (flux_iceagent_getIndex(session, ip) == -1) {
		candidate = (FluxCandidate*) std::calloc(
				sizeof(FluxCandidate), 1);
		candidate->candidateType = FluxIcePeerReflexive;
		(candidate->address) = (*(ip));
		session->remote_candidates.push(candidate);
		pair = (FluxCandidatePair*) std::calloc(
				sizeof(FluxCandidatePair), 1);
		pair->remoteCandidate = candidate;
		fluxrtc::str::fillRandomAlphaNum(pair->tid, 12);
		session->pair.push(pair);
	}
	return err;
}


static std::string formatStunRelAddr(FluxIceSession* iceSession) {
	char ip[64]{};
	auto* rtcSession = static_cast<FluxRtcSession*>(iceSession->rtcSession);
	rtcSession->context.sock->session.local_addr.writeIpString(ip, sizeof(ip));
	char str[128]{};
	std::snprintf(str, sizeof(str), " raddr %s rport %d", ip, iceSession->localPort);
	return std::string(str);
}

void flux_iceagent_addLocalCandidate(FluxIceAgentSession* session,
                                     FluxCandidate* candidate) {
	auto* iceSession = static_cast<FluxIceSession*>(session->iceSession);
	const std::string stunStr =
	    (candidate->candidateType == FluxIceServerReflexive) ? formatStunRelAddr(iceSession) : std::string{};

	std::string candidateJson = candidate->toJson(session->foundation++, iceSession->local_ufrag, stunStr);
	if (!candidateJson.empty() && iceSession->callback.onIceCandidate) {
		iceSession->callback.onIceCandidate(iceSession->uid, candidateJson);
	}
}

static void flux_iceagent_createHostCandidate(FluxIceAgentSession *session,
		FluxIceSession *iceSession, FluxRtcSession *rtcSession) {
	const auto iplists = fluxrtc::net::localIpAddresses(rtcSession->context.peerInfo->familyType);

	for (const auto& ip : iplists) {
		FluxCandidate *candidate = (FluxCandidate*) std::calloc(
				sizeof(FluxCandidate), 1);
		candidate->candidateType = FluxIceHost;
		candidate->socketProtocol =
				static_cast<FluxSocketProtocol>(rtcSession->context.peerInfo->rtc.rtcSocketProtocol);
		candidate->address.set(ip,
				static_cast<uint16_t>(rtcSession->context.peerInfo->rtc.rtcLocalPort),
				rtcSession->context.peerInfo->familyType, candidate->socketProtocol);

		session->local_candidates.push(candidate);
		flux_iceagent_addLocalCandidate(session, candidate);
	}
}

static int32_t flux_iceagent_initTurn(FluxIceSession *session) {

	int32_t count = 0;
	int32_t maxWaitCount = 100;
	fluxbool response = fluxtrue;
	FluxRtcSession *rtcSession = (FluxRtcSession*) session->rtcSession;
	FluxRtcSocket *sock =NULL;
	int32_t port;

	maxWaitCount = rtcSession->context.peerInfo->rtc.maxTurnWaitTime/20;

	if (!session->turnconn) {
		sock = new FluxRtcSocket();

		port = rtcSession->context.peerInfo->rtc.rtcLocalPort++;

		sock->init(rtcSession->context.peerInfo->familyType, session->turnSocketProtocol, port);

		while (fluxtrue) {
			if (sock->listen() == Flux_Ok)
				break;
			port = rtcSession->context.peerInfo->rtc.rtcLocalPort++;
			(sock->session.local_addr).setPort(static_cast<uint16_t>(port));
			if (rtcSession->context.peerInfo->rtc.rtcLocalPort > 65000)
				rtcSession->context.peerInfo->rtc.rtcLocalPort = 15000;
		}

		session->turnconn = std::make_unique<FluxTurnConnection>(session, sock, port);
	}

	session->turnconn->start();
	session->isTurnAllocated = fluxtrue;

	while (count < maxWaitCount && !session->turnconn->isAllocated()) {
		if (session->turnconn->session.errorCode) {
			fluxrtc::log::error("turn handle fail(%d)",session->turnconn->session.errorCode);
			response = fluxfalse;
			break;
		}
		fluxrtc::thread::sleepMillis(20);
		count++;
	}

	if (!response || count >= maxWaitCount) {
		session->isTurnAllocated = fluxfalse;
		session->turnconn->stop();
		if(count >= maxWaitCount)
			fluxrtc::log::error("turn request timeout!");
		return ERROR_RTC_TURN;
	}

	(session->server.turnAddress) = (session->turnconn->session.relayAddress);
	return Flux_Ok;
}

static int32_t flux_iceagent_requestTurnServer(FluxIceSession *session,
		FluxTurnReceiveCallback receive, int32_t turnUid, fluxrtc::net::IpAddress *addr) {
	fluxbool response = fluxtrue;
	int32_t count = 0;
	int32_t maxWaitCount = 100;

	if (!session->turnconn) {
		flux_iceagent_initTurn(session);
	} else if (!session->isTurnAllocated) {
		return ERROR_RTC_TURN;
	}

	session->turnconn->addPeer(turnUid, std::move(receive), addr);

	session->isTurnReady = fluxfalse;

	while (count < maxWaitCount && !session->turnconn->isReady()) {
		if (session->turnconn->session.errorCode) {
			response = fluxfalse;
			break;
		}
		fluxrtc::thread::sleepMillis(20);
		count++;
	}

	if (!response || count >= maxWaitCount) {
		session->isTurnReady = fluxfalse;
		session->turnconn->removePeer(turnUid);
		return ERROR_RTC_TURN;
	}
	if (session->turnStart)
		session->turnStart();
	session->isTurnReady = fluxtrue;
	return Flux_Ok;
}

static int32_t flux_iceagent_sendTurnCandidate(FluxIceAgentSession *session){
	FluxIceSession *iceSession = (FluxIceSession*) session->iceSession;
	FluxRtcSession *rtcSession = (FluxRtcSession*) iceSession->rtcSession;
	FluxCandidate *turnCandidate = (FluxCandidate*) std::calloc(
			sizeof(FluxCandidate), 1);
	turnCandidate->candidateType = FluxIceRelayed;
	turnCandidate->socketProtocol =
			static_cast<FluxSocketProtocol>(rtcSession->context.peerInfo->rtc.rtcSocketProtocol);
	(turnCandidate->address) = (iceSession->server.turnAddress);
	session->local_candidates.push(turnCandidate);
	flux_iceagent_addLocalCandidate(session, turnCandidate);
	return Flux_Ok;
}

void* flux_iceagent_gather_thread(void *obj) {
	int32_t i;
	int32_t err = Flux_Ok;
	FluxIceAgentSession *session = (FluxIceAgentSession*) obj;
	FluxIceSession *iceSession = (FluxIceSession*) session->iceSession;
	FluxRtcSession *rtcSession = (FluxRtcSession*) iceSession->rtcSession;

	session->gather_isStart = fluxtrue;
	iceSession->gatherState = FluxIceGathering;
	if (iceSession->callback.onIceGatheringState)
		iceSession->callback.onIceGatheringState(iceSession->uid, FluxIceGathering);

	if(rtcSession->context.peerInfo->rtc.iceTransportPolicy==FluxTransportAll){
		flux_iceagent_createHostCandidate(session, iceSession, rtcSession);
		//FluxIceServerReflexive
		if (rtcSession->context.peerInfo->rtc.iceCandidateType > FluxIceHost) {
			if (rtcSession->context.peerInfo->iceMode == FluxIceModeFull && iceSession->candidateType > FluxIceHost) {

				if ((err = rtcSession->ice.requestStunServer()) != Flux_Ok) {
					fluxrtc::log::error("\ngather stun candidate fail(%d)", err);
				}
			}
			if (iceSession->server.stunRequestOk) {
				FluxCandidate *candidate = (FluxCandidate*) std::calloc(
						sizeof(FluxCandidate), 1);
				candidate->candidateType = FluxIceServerReflexive;
				candidate->socketProtocol =
						static_cast<FluxSocketProtocol>(rtcSession->context.peerInfo->rtc.rtcSocketProtocol);
				(candidate->address) = (iceSession->server.stunAddress);

				session->local_candidates.push(candidate);
				flux_iceagent_addLocalCandidate(session, candidate);
			}
			iceSession->gatherCandidateType = FluxIceServerReflexive;
		}

		fluxrtc::thread::sleepMicros(static_cast<uint64_t>(session->gatherTurnWaitTime));
	}
	//FluxIceRelayed
	if (rtcSession->context.state < Flux_Conn_State_Connected
			&& iceSession->iceState == FluxIceNew
			&& rtcSession->context.peerInfo->rtc.iceCandidateType
					== FluxIceRelayed) {

		if (flux_iceagent_initTurn(iceSession) == Flux_Ok) {
			if(!rtcSession->isControlled){
				flux_iceagent_sendTurnCandidate(session);
				fluxrtc::thread::sleepMillis(1200);
			}

			int32_t maxCount=0;

			while (session->remote_candidates.empty() && maxCount < 50) {
				fluxrtc::thread::sleepMillis(20);
				maxCount++;
			}

			session->isTurnAddPeer = fluxfalse;
			for (i = 0; i < session->remote_candidates.size(); i++) {
				FluxCandidate *remote = session->remote_candidates[i];
				if (remote == NULL)
					continue;

				if (flux_iceagent_requestTurnServer(iceSession,
						iceSession->receive, i, &remote->address) != Flux_Ok) {
					char ip[64] = { 0 };
					(remote->address).writeIpString(ip, sizeof(ip));
					fluxrtc::log::error("\nturn add peer(%s,%hu) fail!", ip,
							(remote->address).port());
				} else {
					iceSession->gatherCandidateType = FluxIceRelayed;
					session->isTurnAddPeer = fluxtrue;
				}

			}

			if (session->isTurnAddPeer) {
				for (i = 0; i < 100; i++) {
					if (iceSession->turnconn->isAllReady())
						break;
					fluxrtc::thread::sleepMillis(5);
				}

				if(rtcSession->isControlled){
					//flux_usleep(50*1000);
					flux_iceagent_sendTurnCandidate(session);
				}


			}

		} else {
			fluxrtc::log::error("request turn fail!");
			iceSession->turnconn.reset();
		}
	}

	iceSession->gatherState = FluxIceGatherComplete;

	if (iceSession->callback.onIceGatheringState)
		iceSession->callback.onIceGatheringState(iceSession->uid, FluxIceGatherComplete);
	session->gather_isStart = false;

	return NULL;
}

static int32_t flux_iceagent_startGather(void *psession) {
	FluxIceAgentSession *session = (FluxIceAgentSession*) psession;
	if (session->gather_isStart)
		return Flux_Ok;
	if (session->gatherThread.joinable()) {
		session->gatherThread.join();
	}
	try {
		session->gatherThread = std::thread([session]() {
			flux_iceagent_gather_thread(session);
		});
	} catch (...) {
		fluxrtc::log::error("FluxThread::start could not start thread");
		return ERROR_THREAD;
	}
	return Flux_Ok;
}

static int32_t flux_iceagent_checkConnection(void *psession, int32_t turnUid,
		FluxCandidatePair *pair) {

	int32_t err = Flux_Ok;
	FluxIceAgentSession *session = (FluxIceAgentSession*) psession;
	FluxIceSession *iceSession = NULL;
	FluxRtcSession *rtcSession = NULL;

	char *stundata = NULL;
	int32_t nb = 0;

	if (psession == NULL || pair == NULL)
			return ERROR_RTC_ICE;

	iceSession = (FluxIceSession*) session->iceSession;
	rtcSession = (FluxRtcSession*) iceSession->rtcSession;

	iceSession->stun.getRequestStunPacket(rtcSession, pair->tid,
			iceSession->remoteIcePwd, &stundata, &nb);


	if (iceSession->gatherCandidateType == FluxIceRelayed) {
		if (iceSession->turnconn->isAllReady() &&
		    (err = iceSession->turnconn->sendData(turnUid, stundata, nb)) != Flux_Ok) {
			fluxrtc::log::error("send turn data fail(%d)!", err);
			err = ERROR_RTC_ICE_AGENT;
		}
	} else if(rtcSession->context.peerInfo->rtc.iceTransportPolicy==FluxTransportAll){
       // char ip[64]={0};
       // (pair->remoteCandidate->address).writeIpString(ip, 64);
       // fluxrtc::log::trace("\ncheck candidate address ip=%s,port=%hu,stun nb=%d",ip,(pair->remoteCandidate->address).port(),nb);
        if (nb> 0&&(err=rtcSession->context.sock->writeTo(&pair->remoteCandidate->address,stundata, nb))!=Flux_Ok) {
			fluxrtc::log::error("send stun fail(%d)!", err);
			err = ERROR_RTC_ICE_AGENT;
		}
	}
	std::free(stundata);
	stundata = nullptr;
	return err;
}

void* flux_iceagent_connectivity_thread(void *obj) {
	int32_t i;
    uint64_t startTime = fluxrtc::time::uptimeMicros();
	FluxCandidatePair *pair;
	FluxIceAgentSession *session = (FluxIceAgentSession*) obj;
	FluxIceSession *iceSession = (FluxIceSession*) session->iceSession;
	FluxRtcSession *rtcSession = (FluxRtcSession*) iceSession->rtcSession;

	if (session->connect_isStart)
		return Flux_Ok;

	session->connect_isStart = true;
	session->connect_isLoop = true;
	if(rtcSession->isControlled)
		fluxrtc::thread::sleepMillis(200);

	while (session->connect_isLoop && !iceSession->isPaired
			&& iceSession->iceState == FluxIceNew) {
		if ((fluxrtc::time::uptimeMicros() - startTime) / 1000
				> session->maxCheckTime) {
			iceSession->iceState = FluxIceFail;
			rtcSession->ice.onIceStateChange(FluxIceFail);
			session->connect_isLoop = false;
			break;
		}

		if (!session->pair.empty()) {
			std::lock_guard<std::mutex> lock(session->connectMutex);
			for (i = 0; i < session->pair.size(); i++) {
				pair = session->pair[i];
				flux_iceagent_checkConnection(session, i, pair);
			}
		}

		fluxrtc::thread::sleepMillis(100);
	}

	session->connect_isStart = false;

	return NULL;
}

static int32_t flux_iceagent_startConnectivity(void *psession) {

	FluxIceAgentSession *session = (FluxIceAgentSession*) psession;
	if (session->connectThread.joinable()) {
		session->connectThread.join();
	}
	try {
		session->connectThread = std::thread([session]() {
			flux_iceagent_connectivity_thread(session);
		});
	} catch (...) {
		fluxrtc::log::error("FluxThread::start could not start thread");
		return ERROR_THREAD;
	}
	return Flux_Ok;
}

static void flux_iceagent_stopGather(void *psession) {
	if (psession == NULL)
		return;
}

static void flux_iceagent_stopConnectivity(void *psession) {
	FluxIceAgentSession *session = (FluxIceAgentSession*) psession;
	if (psession == NULL)
		return;

	session->connect_isLoop = false;
}

static FluxCandidate* flux_iceagent_getLocalCandidate(FluxIceAgentSession *session,
		fluxrtc::net::IpAddress *address) {
	int32_t i;
	FluxCandidate *candidate;
	for (i = 0; i < session->local_candidates.size(); i++) {
		candidate = session->local_candidates[i];
		if ((candidate->address).equalsEndpoint(*(address))) {
			return candidate;
		}
	}
	return NULL;
}

static int32_t flux_iceagent_on_stun(void *psession, FluxStunPacket *response) {
	int32_t i;
	FluxCandidatePair *pair;
	FluxIceAgentSession *session = (FluxIceAgentSession*) psession;
	FluxIceSession *iceSession = NULL;

	if (psession == NULL)
			return ERROR_RTC_ICE;
	iceSession = (FluxIceSession*) session->iceSession;
	if (iceSession->isPaired)
		return Flux_Ok;


	for (i = 0; i < session->pair.size(); i++) {
		pair = session->pair[i];
		if (std::memcmp(response->transcation_id, pair->tid, 12) == 0) {
			pair->responsed = fluxtrue;
			iceSession->isPaired = fluxtrue;
			iceSession->turnUid = i;
			pair->localCandidate = flux_iceagent_getLocalCandidate(session,
					&response->address);
		}
	}


	return Flux_Ok;
}

static int32_t flux_iceagent_on_server_stun(void *psession, FluxStunPacket *request) {

	int32_t i;
	FluxCandidate *remote;
	FluxIceAgentSession *session = (FluxIceAgentSession*) psession;
	FluxIceSession *iceSession = NULL;
	if (psession == NULL)
			return ERROR_RTC_ICE;
	iceSession = (FluxIceSession*) session->iceSession;

	if (iceSession->isPaired)
		return Flux_Ok;


	for (i = 0; i < session->remote_candidates.size(); i++) {
		remote = session->remote_candidates[i];
		if ((request->address).equalsEndpoint(remote->address)) {
			iceSession->turnUid = i;
			iceSession->isPaired = fluxtrue;
		}
	}

	return Flux_Ok;
}

static FluxCandidate* flux_iceagent_getRemoteCandidateByTurn(void *psession) {
	FluxIceAgentSession *session = (FluxIceAgentSession*) psession;
	if (psession == NULL)
		return NULL;

	if (!session->remote_candidates.empty())
		return session->remote_candidates[0];
	return NULL;
}

FluxIceAgent::FluxIceAgent() = default;

FluxIceAgent::~FluxIceAgent() {
	destroy();
}

void FluxIceAgent::init(void* iceSession) {
	if (session_) {
		return;
	}
	session_ = std::make_unique<FluxIceAgentSession>();
	session_->iceSession = iceSession;
	session_->local_candidates.reserve(5);
	session_->remote_candidates.reserve(5);
	session_->pair.reserve(5);
}

void FluxIceAgent::destroy() {
	if (!session_) {
		return;
	}

	session_->connect_isLoop = false;

	if (session_->gatherThread.joinable()) {
		session_->gatherThread.join();
	}
	if (session_->connectThread.joinable()) {
		session_->connectThread.join();
	}

	session_->local_candidates.destroyAndFreeElements();
	session_->remote_candidates.destroyAndFreeElements();
	session_->pair.destroyAndFreeElements();

	session_.reset();
}

int32_t FluxIceAgent::addRemoteCandidate(char* candidateStr) {
	return flux_iceagent_addRemoteCandidate(session_.get(), candidateStr);
}

int32_t FluxIceAgent::addRemoteSdpCandidate(FluxCandidate* candidate) {
	return flux_iceagent_addRemoteSdpCandidate(session_.get(), candidate);
}

int32_t FluxIceAgent::addRemoteCandidate2(fluxrtc::net::IpAddress* ip) {
	return flux_iceagent_addRemoteCandidate2(session_.get(), ip);
}

FluxCandidate* FluxIceAgent::getRemoteCandidateByTurn() {
	return flux_iceagent_getRemoteCandidateByTurn(session_.get());
}

int32_t FluxIceAgent::startGather() {
	if (!session_) {
		return ERROR_RTC_ICE;
	}
	return flux_iceagent_startGather(session_.get());
}

void FluxIceAgent::stopGather() {
	flux_iceagent_stopGather(session_.get());
}

int32_t FluxIceAgent::startConnectivity() {
	if (!session_) {
		return ERROR_RTC_ICE;
	}
	return flux_iceagent_startConnectivity(session_.get());
}

void FluxIceAgent::stopConnectivity() {
	flux_iceagent_stopConnectivity(session_.get());
}

int32_t FluxIceAgent::onStun(FluxStunPacket* response) {
	return flux_iceagent_on_stun(session_.get(), response);
}

int32_t FluxIceAgent::onServerStun(FluxStunPacket* request) {
	return flux_iceagent_on_server_stun(session_.get(), request);
}
