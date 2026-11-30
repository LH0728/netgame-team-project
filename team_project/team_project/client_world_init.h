#pragma once

// Included after the common snapshot decoder in team_ple.cpp.
// Validate the entire initial world before replacing any live game state.
static bool applyInitialWorld(const std::vector<char>& body) {
    if (body.size() < Protocol::WORLD_INIT_HEADER_SIZE) return false;
    auto u32 = [&](std::size_t offset) {
        std::uint32_t value;
        std::memcpy(&value, body.data() + offset, 4);
        return ntohl(value);
    };
    const auto tickRate = u32(4);
    const auto players = u32(27), planetCount = u32(31);
    const auto asteroidCount = u32(35), projectiles = u32(39);
    const std::uint64_t expected = Protocol::WORLD_INIT_HEADER_SIZE
        + std::uint64_t(players) * Protocol::PLAYER_STATE_SIZE
        + std::uint64_t(planetCount) * Protocol::PLANET_STATE_SIZE
        + std::uint64_t(asteroidCount) * Protocol::ASTEROID_STATE_SIZE
        + std::uint64_t(projectiles) * Protocol::PROJECTILE_STATE_SIZE;
    if (tickRate == 0 || tickRate > 1000 || expected != body.size() ||
        asteroidCount > Protocol::MAX_ASTEROIDS || planetCount != planets.size() ||
        projectiles > Protocol::MAX_PROJECTILES) return false;

    const std::size_t playerOffset = Protocol::WORLD_INIT_HEADER_SIZE;
    const std::size_t planetOffset = playerOffset + std::size_t(players) * Protocol::PLAYER_STATE_SIZE;
    const std::size_t asteroidOffset = planetOffset + std::size_t(planetCount) * Protocol::PLANET_STATE_SIZE;
    const std::size_t projectileOffset = asteroidOffset + std::size_t(asteroidCount) * Protocol::ASTEROID_STATE_SIZE;
    std::vector<char> snapshotBody;
    auto append = [&](std::size_t first, std::size_t last) {
        snapshotBody.insert(snapshotBody.end(), body.begin() + first, body.begin() + last);
    };
    append(0, 4); append(8, 27); append(27, 31); append(39, 43); append(31, 35);
    append(playerOffset, planetOffset);
    append(projectileOffset, body.size());
    append(planetOffset, asteroidOffset);
    WorldSnapshot snapshot;
    if (!decodeSnapshotBody(snapshotBody, snapshot)) return false;

    constexpr float timeUnitsPerSecond = 0.5f / worldTickSeconds;
    const float nextTime = snapshot.header.world.globalTime * timeUnitsPerSecond;
    std::vector<AsteroidData> nextAsteroids;
    nextAsteroids.reserve(asteroidCount);
    std::unordered_set<std::uint32_t> ids;
    std::size_t offset = asteroidOffset;
    auto readFloat = [&]() {
        const auto bits = u32(offset);
        offset += 4;
        float value;
        std::memcpy(&value, &bits, 4);
        return value;
    };
    for (std::uint32_t i = 0; i < asteroidCount; ++i) {
        AsteroidData asteroid{};
        asteroid.asteroidId = u32(offset); offset += 4;
        float values[13];
        for (auto& value : values) {
            value = readFloat();
            if (!std::isfinite(value)) return false;
        }
        const auto health = u32(offset); offset += 4;
        const glm::vec3 axis(values[10], values[11], values[12]);
        if (asteroid.asteroidId == 0 || !ids.insert(asteroid.asteroidId).second ||
            health == 0 || health > INT32_MAX || values[6] <= 0 || values[7] <= 0 ||
            values[6] > values[7] || std::abs(glm::length(axis) - 1.0f) > 0.001f) return false;
        asteroid.velocity = glm::vec3(values[3], values[4], values[5]) / timeUnitsPerSecond;
        asteroid.position = glm::vec3(values[0], values[1], values[2]) - asteroid.velocity * nextTime;
        asteroid.size = values[6]; asteroid.initialSize = values[7];
        asteroid.rotationSpeed = values[9] / timeUnitsPerSecond;
        asteroid.rotationOffset = values[8] - asteroid.rotationSpeed * nextTime;
        asteroid.rotationAxis = axis;
        asteroid.health = static_cast<int>(health);
        if (!std::isfinite(asteroid.position.x) || !std::isfinite(asteroid.position.y) ||
            !std::isfinite(asteroid.position.z) || !std::isfinite(asteroid.rotationOffset)) return false;
        nextAsteroids.push_back(asteroid);
    }
    if (!applySnapshot(snapshot, connection.playerId())) return false;
    asteroids.swap(nextAsteroids);
    return true;
}
