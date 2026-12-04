#pragma once

static std::uint32_t readWorldU32(const std::vector<char>& body, std::size_t offset) {
    std::uint32_t value;
    std::memcpy(&value, body.data() + offset, 4);
    return ntohl(value);
}

static bool decodeAsteroidState(const std::vector<char>& body, std::size_t offset,
    float time, AsteroidData& asteroid) {
    asteroid.asteroidId = readWorldU32(body, offset);
    offset += 4;
    float values[13];
    for (auto& value : values) {
        const auto bits = readWorldU32(body, offset);
        offset += 4;
        std::memcpy(&value, &bits, 4);
        if (!std::isfinite(value)) return false;
    }
    const auto health = readWorldU32(body, offset);
    const glm::vec3 axis(values[10], values[11], values[12]);
    if (asteroid.asteroidId == 0 || health > INT32_MAX || values[6] < 0 || values[7] <= 0 ||
        (health == 0) != (values[6] == 0) || values[6] > values[7] ||
        std::abs(glm::length(axis) - 1.0f) > 0.001f) return false;

    constexpr float timeUnitsPerSecond = 0.5f / worldTickSeconds;
    asteroid.velocity = glm::vec3(values[3], values[4], values[5]) / timeUnitsPerSecond;
    asteroid.position = glm::vec3(values[0], values[1], values[2]) - asteroid.velocity * time;
    asteroid.size = values[6];
    asteroid.initialSize = values[7];
    asteroid.rotationSpeed = values[9] / timeUnitsPerSecond;
    asteroid.rotationOffset = values[8] - asteroid.rotationSpeed * time;
    asteroid.rotationAxis = axis;
    asteroid.health = static_cast<int>(health);
    return std::isfinite(asteroid.position.x) && std::isfinite(asteroid.position.y) &&
        std::isfinite(asteroid.position.z) && std::isfinite(asteroid.rotationOffset);
}

static bool applyAsteroidDelta(const std::vector<char>& body) {
    if (body.size() < Protocol::ASTEROID_DELTA_HEADER_SIZE) return false;
    const auto count = readWorldU32(body, 4);
    if (count > Protocol::MAX_ASTEROIDS ||
        body.size() != Protocol::ASTEROID_DELTA_HEADER_SIZE + count * Protocol::ASTEROID_STATE_SIZE) return false;

    // Existing asteroids keep their initial-world trajectories. Damage changes health and size.
    std::vector<AsteroidData> changes(count);
    std::unordered_set<std::uint32_t> ids;
    const float time = static_cast<float>(readWorldU32(body, 0)) * 0.5f;
    std::size_t offset = Protocol::ASTEROID_DELTA_HEADER_SIZE;
    for (auto& change : changes) {
        if (!decodeAsteroidState(body, offset, time, change) ||
            !ids.insert(change.asteroidId).second) return false;
        offset += Protocol::ASTEROID_STATE_SIZE;
    }
    for (const auto& change : changes) {
        const auto existing = std::find_if(asteroids.begin(), asteroids.end(), [&](const AsteroidData& asteroid) {
            return asteroid.asteroidId == change.asteroidId;
        });
        if (existing == asteroids.end()) continue;
        if (change.health == 0) {
            asteroids.erase(existing);
        } else {
            existing->health = change.health;
            existing->size = change.size;
        }
    }
    return true;
}

// Included after the common snapshot decoder in team_ple.cpp.
// Validate the entire initial world before replacing any live game state.
static bool applyInitialWorld(const std::vector<char>& body) {
    if (body.size() < Protocol::WORLD_INIT_HEADER_SIZE) return false;
    auto u32 = [&](std::size_t offset) { return readWorldU32(body, offset); };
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
    for (std::uint32_t i = 0; i < asteroidCount; ++i) {
        AsteroidData asteroid{};
        if (!decodeAsteroidState(body, offset, nextTime, asteroid) ||
            asteroid.health == 0 || !ids.insert(asteroid.asteroidId).second) return false;
        nextAsteroids.push_back(asteroid);
        offset += Protocol::ASTEROID_STATE_SIZE;
    }
    if (!applySnapshot(snapshot, connection.playerId())) return false;
    asteroids.swap(nextAsteroids);
    return true;
}
