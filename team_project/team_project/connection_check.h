#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <cstring>
#include "netframe.h"
#pragma comment(lib, "Ws2_32.lib")

class ConnectionCheck {
    SOCKET socket_ = INVALID_SOCKET;
    bool started_ = false;
    std::uint32_t playerId_ = 0;
    std::uint32_t sessionId_ = 0;
    bool matchStarted_ = false;
    std::uint32_t nextSendSequence_ = 2;
    SendState sendState_;
    MatchHeartbeat heartbeat_;
public:
    ConnectionCheck() = default;
    ConnectionCheck(const ConnectionCheck&) = delete;
    ConnectionCheck& operator=(const ConnectionCheck&) = delete;
    ~ConnectionCheck() { closeConnection(); }

    std::uint32_t playerId() const { return playerId_; }
    std::uint32_t sessionId() const { return sessionId_; }
    bool matchStarted() const { return matchStarted_; }
    bool startMatch() {
        if (sessionId_ == 0 || matchStarted_ || !sendState_.sendQueue.empty()) return false;
        heartbeat_ = {};
        matchStarted_ = true;
        return true;
    }
    bool queueInput(bool (*takeFrame)(std::uint32_t, std::vector<char>&)) {
        if (!matchStarted_ || sendState_.sendQueue.size() >= MAX_TCP_QUEUE_FRAMES) return false;
        std::vector<char> frame;
        if (!takeFrame(nextSendSequence_, frame)) return false;
        sendState_.sendQueue.push_back(std::move(frame));
        if (++nextSendSequence_ == 0) nextSendSequence_ = 1;
        return true;
    }

    bool receiveHeartbeat(const DecodedFrame& frame) {
        return matchStarted_ && heartbeat_.receive(frame, sendState_, nextSendSequence_);
    }

    bool pollHeartbeat() {
        return !matchStarted_ || heartbeat_.poll(sendState_, nextSendSequence_);
    }

    bool sendReady(std::uint32_t initializationId) {
        if (sessionId_ == 0 || initializationId != sessionId_ || nextSendSequence_ != 2) return false;
        std::vector<char> body(4), frame;
        const auto id = htonl(initializationId);
        std::memcpy(body.data(), &id, 4);
        if (!encodeFrame(Protocol::MessageType::CLIENT_READY, nextSendSequence_, body, frame)) return false;
        sendState_.sendQueue.push_back(std::move(frame));
        ++nextSendSequence_;
        return true;
    }

    // 게임 타이머에서 호출합니다. 논블로킹 소켓이므로 수신을 기다리며 멈추지 않습니다.
    bool receiveFrames(std::vector<DecodedFrame>& frames) {
        frames.clear();
        if (socket_ == INVALID_SOCKET) return false;
        if (!flushSendQueue(socket_, sendState_)) {
            closeConnection();
            return false;
        }
        char bytes[16384];
        const int count = recv(socket_, bytes, sizeof(bytes), 0);
        if (count == SOCKET_ERROR) {
            const int error = WSAGetLastError();
            if (error == WSAEWOULDBLOCK) return true;
            std::cerr << "[Client] recv failed: " << error << std::endl;
            closeConnection();
            return false;
        }
        if (count == 0) {
            std::cerr << "[Client] Host closed the connection." << std::endl;
            closeConnection();
            return false;
        }
        heartbeat_.lastReceived = MatchHeartbeat::Clock::now();
        receiveBuffer_.insert(receiveBuffer_.end(), bytes, bytes + count);
        if (!decodeFrames(receiveBuffer_, frames)) {
            closeConnection();
            return false;
        }
        return true;
    }

    void disconnect() { closeConnection(); }

    bool connectToHost(const char* ip, unsigned short port) {
        closeConnection();
        WSADATA data{};
        const int result = WSAStartup(MAKEWORD(2, 2), &data);
        if (result != 0) {
            std::cerr << "[Client] WSAStartup failed: " << result << std::endl;
            return false;
        }
        started_ = true;
        socket_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (socket_ == INVALID_SOCKET) return failed("socket", WSAGetLastError());
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        if (inet_pton(AF_INET, ip, &address.sin_addr) != 1) return failed("IPv4 address", WSAEINVAL);
        u_long nonblocking = 1;
        if (ioctlsocket(socket_, FIONBIO, &nonblocking) == SOCKET_ERROR)
            return failed("ioctlsocket", WSAGetLastError());
        if (connect(socket_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR) {
            const int error = WSAGetLastError();
            if (error != WSAEWOULDBLOCK) return failed("connect", error);
            fd_set writable, errors;
            FD_ZERO(&writable); FD_ZERO(&errors);
            FD_SET(socket_, &writable); FD_SET(socket_, &errors);
            timeval timeout{2, 0};
            const int ready = select(0, nullptr, &writable, &errors, &timeout);
            if (ready == 0) return failed("connect timeout", WSAETIMEDOUT);
            if (ready == SOCKET_ERROR) return failed("select", WSAGetLastError());
            int socketError = 0;
            int length = sizeof(socketError);
            if (getsockopt(socket_, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&socketError), &length) == SOCKET_ERROR)
                return failed("getsockopt", WSAGetLastError());
            if (socketError != 0) return failed("connect", socketError);
        }
        std::cout << "[Client] Connected to " << ip << ':' << port << std::endl;
        return joinSession();
    }
private:
    std::vector<char> receiveBuffer_;
    using Clock = std::chrono::steady_clock;

    static std::uint16_t readNetworkU16(const unsigned char* bytes) {
        return static_cast<std::uint16_t>((static_cast<std::uint16_t>(bytes[0]) << 8) | bytes[1]);
    }
    static std::uint32_t readNetworkU32(const unsigned char* bytes) {
        return (static_cast<std::uint32_t>(readNetworkU16(bytes)) << 16) | readNetworkU16(bytes + 2);
    }

    bool transferHandshakeBytes(unsigned char* bytes, int size, bool sending, Clock::time_point deadline) {
        const char* step = sending ? "join request send" : "join approval receive";
        int offset = 0;
        while (offset < size) {
            const auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(
                deadline - Clock::now()).count();
            if (remaining <= 0) return failed("join timeout", WSAETIMEDOUT);
            fd_set ready;
            FD_ZERO(&ready); FD_SET(socket_, &ready);
            timeval timeout{static_cast<long>(remaining / 1000000),
                static_cast<long>(remaining % 1000000)};
            const int result = select(0, sending ? nullptr : &ready,
                sending ? &ready : nullptr, nullptr, &timeout);
            if (result == 0) return failed("join timeout", WSAETIMEDOUT);
            if (result == SOCKET_ERROR) return failed("join select", WSAGetLastError());
            char* current = reinterpret_cast<char*>(bytes + offset);
            const int transferred = sending ? send(socket_, current, size - offset, 0)
                : recv(socket_, current, size - offset, 0);
            if (transferred == SOCKET_ERROR) {
                const int error = WSAGetLastError();
                if (error == WSAEWOULDBLOCK) continue;
                return failed(step, error);
            }
            if (transferred == 0) return failed(step, WSAECONNRESET);
            offset += transferred;
        }
        return true;
    }

    bool joinSession() {
        std::vector<char> request;
        if (!encodeFrame(Protocol::MessageType::SESSION_JOIN_REQUEST, 1, {}, request))
            return failed("join request encoding", WSAEINVAL);
        const auto deadline = Clock::now() + std::chrono::seconds(2);
        if (!transferHandshakeBytes(reinterpret_cast<unsigned char*>(request.data()),
            static_cast<int>(request.size()), true, deadline)) return false;
        traceSentFrame(request);

        std::array<unsigned char,
            Protocol::HEADER_SIZE + Protocol::SESSION_JOIN_ACCEPT_BODY_SIZE> approval{};
        if (!transferHandshakeBytes(approval.data(), static_cast<int>(Protocol::HEADER_SIZE), false, deadline))
            return false;
        // Validate the fixed JOIN body length before receiving the body.
        if (readNetworkU16(approval.data() + Protocol::HeaderOffset::VERSION) != Protocol::VERSION ||
            readNetworkU16(approval.data() + Protocol::HeaderOffset::TYPE) !=
                static_cast<std::uint16_t>(Protocol::MessageType::SESSION_JOIN_ACCEPT) ||
            readNetworkU32(approval.data() + Protocol::HeaderOffset::BODY_LENGTH) !=
                Protocol::SESSION_JOIN_ACCEPT_BODY_SIZE ||
            readNetworkU32(approval.data() + Protocol::HeaderOffset::SEQUENCE) != 1)
            return failed("join approval header", WSAEPROTONOSUPPORT);
        if (!transferHandshakeBytes(approval.data() + Protocol::HEADER_SIZE,
            static_cast<int>(Protocol::SESSION_JOIN_ACCEPT_BODY_SIZE), false, deadline)) return false;

        const char* first = reinterpret_cast<const char*>(approval.data());
        std::vector<char> receiveBuffer(first, first + approval.size());
        std::vector<DecodedFrame> frames;
        if (!decodeFrames(receiveBuffer, frames) || frames.size() != 1 || !receiveBuffer.empty() ||
            frames.front().header.type != Protocol::MessageType::SESSION_JOIN_ACCEPT ||
            frames.front().header.sequence != 1 ||
            frames.front().body.size() != Protocol::SESSION_JOIN_ACCEPT_BODY_SIZE)
            return failed("join approval decoding", WSAEPROTONOSUPPORT);
        const auto* body = reinterpret_cast<const unsigned char*>(frames.front().body.data());
        const std::uint32_t playerId = readNetworkU32(body);
        const std::uint32_t sessionId = readNetworkU32(body + 4);
        // Protocol.h assigns remote IDs from 2 upward on each connection.
        if (playerId <= Protocol::HOST_PLAYER_ID || sessionId == 0)
            return failed("join approval IDs", WSAEINVAL);
        playerId_ = playerId;
        sessionId_ = sessionId;
        std::cout << "[Client] Session approved. Player ID: " << playerId_
            << " | Session ID: " << sessionId_ << std::endl;
        return true;
    }

    void closeConnection() {
        receiveBuffer_.clear();
        if (socket_ != INVALID_SOCKET) closesocket(socket_);
        socket_ = INVALID_SOCKET;
        if (started_) WSACleanup();
        started_ = false;
        playerId_ = 0;
        sessionId_ = 0;
        matchStarted_ = false;
        nextSendSequence_ = 2;
        sendState_ = {};
    }

    bool failed(const char* step, int error) {
        std::cerr << "[Client] " << step << " failed: " << error
            << ". Continuing offline." << std::endl;
        closeConnection();
        return false;
    }
};
