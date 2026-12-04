#include <stdexcept>

// Exercise the production simulation without opening GLUT or listening on a port.
#define main graphicalGameMain
#include "team_ple.cpp"
#undef main
#include "game_server/server.cpp"

namespace {
using Protocol::CombatEventType;
using Protocol::MessageType;
using Protocol::TargetKind;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void addPlanet(float distance, int health) {
    PlanetData planet{};
    planet.name = "Test planet";
    planet.distance = distance;
    planet.size = planet.initialSize = 3.0f;
    planet.health = health;
    planet.active = true;
    planets.push_back(planet);
}

void addAsteroid() {
    AsteroidData asteroid{};
    asteroid.asteroidId = 77;
    asteroid.position = {48.0f, 0.0f, 0.0f};
    asteroid.velocity = {0.0f, 0.0f, 0.0f};
    asteroid.size = asteroid.initialSize = 1.0f;
    asteroid.rotationAxis = {0.0f, 1.0f, 0.0f};
    asteroid.health = 1;
    asteroids.push_back(asteroid);
}

void testNearestCollision() {
    addPlanet(51.0f, 30);
    addAsteroid();
    MissileLauncher launcher{Protocol::HOST_PLAYER_ID};
    spawnMissile(launcher, {43.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f});
    updateGameLogic();
    require(asteroids.empty() && planets.front().health == 30,
        "the missile must hit the nearer asteroid only");
    updateGameLogic();
    require(missiles.empty() && planets.front().health == 30,
        "an inactive missile must not deal damage again");
    require(!isSunExploding && !isGameCleared,
        "destroying the last asteroid must not clear an active planet");
    planets.clear();
    std::cout << "PASS nearest collision, one hit, asteroid-only destruction\n";
}

std::vector<DecodedFrame> takeFrames(ClientSession& client) {
    // Drain the same queue the transport uses, then decode the actual wire bytes.
    std::vector<char> received;
    for (const auto& frame : client.sendState.sendQueue) {
        received.insert(received.end(), frame.begin(), frame.end());
    }
    client.sendState = {};
    std::vector<DecodedFrame> frames;
    require(decodeFrames(received, frames) && received.empty(), "could not decode queued frames");
    return frames;
}

std::vector<Protocol::CombatEvent> takeEvents(ClientSession& client) {
    std::vector<Protocol::CombatEvent> events;
    for (const auto& frame : takeFrames(client)) {
        if (frame.header.type != MessageType::COMBAT_EVENT) continue;
        Protocol::CombatEvent event{};
        require(decodeCombatEventBody(frame.body, event), "could not decode combat event");
        events.push_back(event);
    }
    return events;
}

void testSharedCombatAndClear() {
    constexpr std::uint32_t guestId = 2;
    constexpr float targetX = 40.0f;
    addPlanet(targetX, 40);
    const auto initialPlanets = planets;
    addAsteroid();
    hostingNetworkGame = true;
    hostServer.clients.push_back({INVALID_SOCKET, guestId, 1});
    auto& client = hostServer.clients.back();

    std::vector<char> join;
    std::vector<DecodedFrame> request;
    require(encodeFrame(MessageType::SESSION_JOIN_REQUEST, 1, {}, join) &&
        decodeFrames(join, request) && join.empty() && consumeJoinRequest(client, request),
        "could not approve test guest");
    runHostTick();
    const auto initial = takeFrames(client);
    require(initial.size() == 2 && initial[0].header.type == MessageType::SESSION_JOIN_ACCEPT &&
        initial[1].header.type == MessageType::WORLD_STATE_INIT, "wrong initialization frame order");

    MissileLauncher beforeStart{Protocol::HOST_PLAYER_ID};
    spawnMissile(beforeStart, {targetX, 0.0f, -6.0f}, {0.0f, 0.0f, 1.0f});
    runHostTick();
    require(planets.front().health == 30, "host hit should still change the world during joining");
    require(takeFrames(client).empty(), "combat event must wait for MATCH_START");

    std::vector<char> ready;
    require(encodeFrame(MessageType::CLIENT_READY, 2, {0, 0, 0, 1}, ready) &&
        decodeFrames(ready, request) && ready.empty() &&
        consumeClientReady(client, request, static_cast<std::uint32_t>(worldTick + 1)),
        "could not acknowledge initial world");

    MissileLauncher host{Protocol::HOST_PLAYER_ID};
    MissileLauncher guest{guestId};
    spawnMissile(host, {targetX, 0.0f, -6.0f}, {0.0f, 0.0f, 1.0f});
    spawnMissile(guest, {targetX, 0.0f, 6.0f}, {0.0f, 0.0f, -1.0f});
    require(missiles.size() >= 2 && missiles[missiles.size() - 2].ownerPlayerId == Protocol::HOST_PLAYER_ID &&
        missiles.back().ownerPlayerId == guestId, "both owners must launch a missile");
    const auto hostShotId = missiles[missiles.size() - 2].projectileId;
    const auto guestShotId = missiles.back().projectileId;
    runHostTick();
    require(planets.front().health == 10, "both owners must each contribute one hit in the same tick");
    require(captureWorldSnapshot().projectiles.empty(), "spent shots must leave the active list immediately");
    const auto started = takeFrames(client);
    require(started.size() == 3 && started[0].header.type == MessageType::MATCH_START &&
        started[0].header.sequence == 3, "start frame must come before combat");
    for (std::size_t index = 1; index < started.size(); ++index) {
        const auto& frame = started[index];
        Protocol::CombatEvent hit{};
        require(frame.header.type == MessageType::COMBAT_EVENT && frame.header.sequence == index + 3 &&
            decodeCombatEventBody(frame.body, hit) && hit.eventType == CombatEventType::Hit &&
            hit.serverTick == worldTick && hit.eventId == index && hit.damage == 10 &&
            hit.targetKind == TargetKind::Planet && hit.targetId == 1 &&
            hit.sourcePlayerId == (index == 1 ? Protocol::HOST_PLAYER_ID : guestId) &&
            hit.projectileId == (index == 1 ? hostShotId : guestShotId), "wrong same-tick hit attribution");
    }
    std::cout << "PASS start before combat, two same-tick hits with separate owners\n";

    for (std::uint64_t tick = 0; tick < missileFireDelayTicks; ++tick) runHostTick();
    spawnMissile(guest, {targetX, 0.0f, 6.0f}, {0.0f, 0.0f, -1.0f});
    runHostTick();
    require(planets.front().health == 0 && !planets.front().active && isSunExploding &&
        !isGameCleared && asteroids.size() == 1, "last planet must start the explosion while an asteroid remains");
    const auto destruction = takeEvents(client);
    require(destruction.size() == 2 && destruction[0].eventType == CombatEventType::Hit &&
        destruction[1].eventType == CombatEventType::Destroyed && destruction[1].eventId == 4,
        "final planet hit must emit exactly one destruction event");
    for (int tick = 0; isSunExploding && tick < 200; ++tick) runHostTick();
    require(isGameCleared && isSunDestroyed && !isSunExploding && !isOrbiting && !isRotating,
        "the full explosion must finish in a cleared world");
    runHostTick();
    const auto explosion = takeEvents(client);
    require(explosion.size() == 1 && explosion.front().eventType == CombatEventType::SunExplosion &&
        explosion.front().eventId == 5, "the final sun event must be emitted once");

    const auto cleared = captureWorldSnapshot();
    planets = initialPlanets;
    isGameCleared = isSunDestroyed = false;
    require(applySnapshot(cleared, guestId) && isGameCleared && isSunDestroyed &&
        planets.front().health == 0 && !planets.front().active, "client snapshot must apply the host's shared clear");
    hostServer.clients.clear();
    std::cout << "PASS final planet destruction, one explosion, authoritative guest clear\n";
}

void testHostSearchInput() {
    hostingNetworkGame = false;
    const glm::vec3 start = shipPos;
    keyState['w'] = keyState['r'] = true;
    isTyping = true;
    runHostTick();
    require(shipPos == start, "held movement must pause while the host types");

    isLeftButtonDown = true;
    const auto projectileId = nextProjectileId;
    runHostTick();
    require(nextProjectileId == projectileId, "held fire must pause while the host types");
    isLeftButtonDown = false;

    isTyping = false;
    runHostTick();
    require(glm::distance(shipPos, start) > 1.49f, "host movement and boost must resume after search");
    keyState['w'] = keyState['r'] = false;
    std::cout << "PASS host search suppresses held movement and fire\n";
}
}

int main() try {
    testNearestCollision();
    testSharedCombatAndClear();
    testHostSearchInput();
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL " << error.what() << '\n';
    return 1;
}
