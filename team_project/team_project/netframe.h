#pragma once

#include "Protocol.h"
#include <vector>
#include <deque>
#include <chrono>

// encodeFrame(): 메시지 타입, 순번, 본문을 받아 헤더를 붙인 전송 바이트 생성
bool encodeFrame(
    Protocol::MessageType type,
    std::uint32_t sequence,
    const std::vector<char>& body,
    std::vector<char>& outFrame
);

// decodeFrames(): 수신 버퍼에서 완성된 프레임들을 꺼내 헤더와 본문으로 분리
struct DecodedFrame {
    Protocol::FrameHeader header;
    std::vector<char> body;
};

bool decodeFrames(
    std::vector<char>& receiveBuffer,
    std::vector<DecodedFrame>& outFrames);

struct SendState {
    std::deque<std::vector<char>> sendQueue; // 보내려고 대기 중인 프레임들
    std::size_t sendOffset = 0;              // 맨 앞 프레임에서 이미 보낸 바이트 수
};

bool flushSendQueue(SOCKET socket, SendState& state);

bool networkLoop(
    SOCKET socket,
    bool readable,
    bool writable,
    std::vector<char>& receiveBuffer,
    SendState& sendState,
    std::vector<DecodedFrame>& outFrames);

bool checkTimeout(
    std::chrono::steady_clock::time_point startedAt,
    std::chrono::milliseconds timeout);

// 경기 시작 후 연결마다 따로 관리한다.
struct MatchHeartbeat {
    using Clock = std::chrono::steady_clock;
    Clock::time_point lastReceived = Clock::now();
    Clock::time_point requestedAt{};
    std::uint32_t pendingId = 0;

    bool poll(SendState& send, std::uint32_t& nextSequence);
    bool receive(const DecodedFrame& frame, SendState& send, std::uint32_t& nextSequence);
};

constexpr std::size_t MAX_TCP_QUEUE_FRAMES = 256;

void initNetworkConsole(bool server);
void traceSentFrame(const std::vector<char>& frame);
