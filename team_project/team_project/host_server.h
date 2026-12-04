#pragma once

#include "Protocol.h"
#include <vector>

// GLUT 게임 스레드에서 접속 관리, 전투 이벤트 등록, 소켓 송신을 순서대로 처리한다.
bool startHostServer();
bool pollHostServer(std::uint32_t nextWorldTick);
struct HostParticipant {
    std::uint32_t playerId;
    bool hasInput;
    Protocol::PlayerInput input;
};

// 참가 승인 세션과 각 세션의 최신 입력을 이번 틱에 사용할 목록으로 가져온다.
std::vector<HostParticipant> readHostParticipants();
bool hostNeedsWorldInit(std::uint32_t playerId);
// 빈 본문은 초기화 본문 생성 실패로 처리한다.
void queueHostWorldInit(std::uint32_t playerId, const std::vector<char>& body);
// 새 스냅샷을 경기 중인 참가자 모두에게 예약한다.
void queueHostSnapshots();
void queueHostAsteroidDelta(const std::vector<char>& body);
// eventId는 수신 연결별로 부여한다. 호출자는 판정 결과와 발생 틱을 넘긴다.
void publishEvent(const Protocol::CombatEvent& event);
