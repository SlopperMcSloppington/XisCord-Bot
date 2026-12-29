// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdio>
class QWidget;

// GUI thread only. No variable text, URLs, account identifiers, bodies or
// headers cross this interface. The output stream is owned by the caller.
namespace diagnostics {
enum class Request { Login, CheckLogin, Servers, Channels, Messages, Api, Gateway };
enum class Event {
    LoginInputRejected, ChatPaused, VoiceDisabled, VoiceAuthRejected,
    GatewayOpening, GatewayReady, GatewayInvalidSession, GatewayAccountMismatch,
    GatewayInvalidReady, GatewayLoginChanged,
    VoiceJoining, VoiceTransport, VoiceReady, VoiceFailed,
    SharedGateway, GatewayHello, GatewayIdentify, GatewayResuming,
    GatewayResumed, GatewayHeartbeat, GatewayMissed, GatewayTimeout,
    GatewayDisconnected, GatewayRetry, GatewayStopped, GatewayBadFrame,
    GatewayBadResume, ChatPolling, ChatLive, VoiceLeave, VoiceLeft,
    VoiceLeaveTimeout, VoiceState, VoiceServer, VoiceWorker,
    VoiceWebsocket, VoiceHello, VoiceDiscovery, VoiceDiscovered,
    VoiceSecuring, VoiceTimeout, VoiceReceived, VoiceSent,
    VoiceMic, VoiceOutput, VoiceStopped, VoiceReconnecting,
    VoiceDnsError, VoiceConnectError, VoiceEndpointError, VoiceDiscoveryError,
    VoiceUdpError, VoiceProtocolError, VoiceEncryptionError, VoiceNetworkError,
    VoiceRemoved, VoiceCodecError, VoiceCapacity, VoicePeerError,
    VoiceSetupError, VoiceTransportTimeout,
    VoiceEndpointMissing, VoiceEndpointSyntax, VoiceEndpointScheme,
    VoiceEndpointPath, VoiceEndpointQuery, VoiceEndpointHost,
    VoiceEndpointDomain, VoiceEndpointPort, VoiceEndpointAddress,
    VoiceTlsError, VoiceUpgradeError, VoiceEndpointNormalized,
    VoiceEndpointOk, VoiceResolved,
    VoiceGroupReset, VoiceGroupRetry, VoiceGroupRestored, VoiceGroupTimeout,
    VoiceGroupLimit, VoiceTransitionError, VoiceProposalError,
};
void start(std::FILE *stream, std::FILE *copy=nullptr, bool live=false);
bool active();
void response(Request request, int status, int code=-1, long long elapsedMs=-1);
void event(Event phase);
void closed(int closeCode, bool media=false);
void show(QWidget *parent);
}
