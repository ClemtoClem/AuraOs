#include "doom/game.hpp"

#include "lib/text.hpp"
#include "gfx/canvas.hpp"
#include "gfx/color.hpp"

namespace doom {

namespace gfx = aura::gfx;

namespace {

    using aura::kernel::lib::BasicText;
    using aura::gfx::Canvas;
    using aura::gfx::Color;

    struct ThingDef {
        std::uint16_t type;
        ActorKind kind;
        Behavior behavior;
        ItemEffect item;
        const char* sprite;
        std::int16_t health;
        std::int16_t speed;
        std::int16_t radius;
        std::int16_t height;
        std::int16_t damage;
        std::uint8_t pain_chance;
        std::uint8_t solid;
        std::uint8_t shootable;
        std::uint8_t count_kill;
        std::uint8_t count_item;
        std::uint8_t shadow;
    };

    // Types effectivement presents dans les cartes de DOOM1.WAD. Les types
    // absents (monstres d'episodes suivants, objets de deathmatch) sont
    // ignores proprement au chargement.
    constexpr ThingDef THING_DEFS[] = {
        {5,    ActorKind::Item, Behavior::None, ItemEffect::BlueKey,
         "BKEY", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {6,    ActorKind::Item, Behavior::None, ItemEffect::YellowKey,
         "YKEY", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {8,    ActorKind::Item, Behavior::None, ItemEffect::Backpack,
         "BPAK", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {9,    ActorKind::Enemy, Behavior::ShotgunGuy, ItemEffect::None,
         "SPOS", 30, 4, 20, 56, 0, 170, 1, 1, 1, 0, 0},
        {13,   ActorKind::Item, Behavior::None, ItemEffect::RedKey,
         "RKEY", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {24,   ActorKind::Decoration, Behavior::None, ItemEffect::None,
         "POL5", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {34,   ActorKind::Decoration, Behavior::None, ItemEffect::None,
         "CAND", 1000, 0, 8, 16, 0, 0, 0, 0, 0, 0, 0},
        {35,   ActorKind::Decoration, Behavior::None, ItemEffect::None,
         "CBRA", 1000, 0, 16, 16, 0, 0, 0, 0, 0, 0, 0},
        {46,   ActorKind::Decoration, Behavior::None, ItemEffect::None,
         "TRED", 1000, 0, 16, 16, 0, 0, 1, 0, 0, 0, 0},
        {48,   ActorKind::Decoration, Behavior::None, ItemEffect::None,
         "ELEC", 1000, 0, 16, 16, 0, 0, 1, 0, 0, 0, 0},
        {58,   ActorKind::Enemy, Behavior::Demon, ItemEffect::None,
         "SARG", 150, 7, 30, 56, 12, 180, 1, 1, 1, 0, 1},
        {65,   ActorKind::Enemy, Behavior::ShotgunGuy, ItemEffect::None,
         "CPOS", 70, 5, 20, 56, 0, 170, 1, 1, 1, 0, 0},
        {2001, ActorKind::Item, Behavior::None, ItemEffect::Shotgun,
         "SHOT", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2002, ActorKind::Item, Behavior::None, ItemEffect::Chaingun,
         "MGUN", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2003, ActorKind::Item, Behavior::None, ItemEffect::RocketLauncher,
         "LAUN", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2005, ActorKind::Item, Behavior::None, ItemEffect::Chainsaw,
         "CSAW", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2007, ActorKind::Item, Behavior::None, ItemEffect::Bullets,
         "CLIP", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2008, ActorKind::Item, Behavior::None, ItemEffect::Shells,
         "SHEL", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2010, ActorKind::Item, Behavior::None, ItemEffect::Rockets,
         "ROCK", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2011, ActorKind::Item, Behavior::None, ItemEffect::Stimpack,
         "STIM", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2012, ActorKind::Item, Behavior::None, ItemEffect::Medikit,
         "MEDI", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2013, ActorKind::Item, Behavior::None, ItemEffect::Soulsphere,
         "SOUL", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 1, 0},
        {2014, ActorKind::Item, Behavior::None, ItemEffect::HealthBonus,
         "BON1", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 1, 0},
        {2015, ActorKind::Item, Behavior::None, ItemEffect::ArmorBonus,
         "BON2", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 1, 0},
        {2018, ActorKind::Item, Behavior::None, ItemEffect::GreenArmor,
         "ARM1", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2019, ActorKind::Item, Behavior::None, ItemEffect::BlueArmor,
         "ARM2", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2024, ActorKind::Item, Behavior::None, ItemEffect::Invulnerability,
         "PINS", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 1, 0},
        {2025, ActorKind::Item, Behavior::None, ItemEffect::RadiationSuit,
         "SUIT", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2026, ActorKind::Item, Behavior::None, ItemEffect::ComputerMap,
         "PMAP", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 1, 0},
        {2028, ActorKind::Decoration, Behavior::None, ItemEffect::None,
         "COLU", 1000, 0, 16, 16, 0, 0, 1, 0, 0, 0, 0},
        {2035, ActorKind::Enemy, Behavior::Barrel, ItemEffect::None,
         "BAR1", 20, 0, 10, 42, 0, 0, 1, 1, 0, 0, 0},
        {2045, ActorKind::Item, Behavior::None, ItemEffect::Berserk,
         "PVIS", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 1, 0},
        {2046, ActorKind::Item, Behavior::None, ItemEffect::Rockets,
         "BROK", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2047, ActorKind::Item, Behavior::None, ItemEffect::Cells,
         "CELL", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2048, ActorKind::Item, Behavior::None, ItemEffect::Bullets,
         "AMMO", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {2049, ActorKind::Item, Behavior::None, ItemEffect::Shells,
         "SBOX", 1000, 0, 20, 16, 0, 0, 0, 0, 0, 0, 0},
        {3001, ActorKind::Enemy, Behavior::Imp, ItemEffect::None,
         "TROO", 60, 4, 20, 56, 0, 200, 1, 1, 1, 0, 0},
        {3002, ActorKind::Enemy, Behavior::Demon, ItemEffect::None,
         "SARG", 150, 7, 30, 56, 0, 180, 1, 1, 1, 0, 0},
        {3003, ActorKind::Enemy, Behavior::Baron, ItemEffect::None,
         "BOSS", 1000, 5, 24, 64, 0, 60, 1, 1, 1, 0, 0},
        {3004, ActorKind::Enemy, Behavior::Zombie, ItemEffect::None,
         "POSS", 20, 4, 20, 56, 0, 200, 1, 1, 1, 0, 0},
    };

    [[nodiscard]] const ThingDef* FindDef(std::uint16_t type) {
        for (const ThingDef& def : THING_DEFS) {
            if (def.type == type) return &def;
        }
        return nullptr;
    }

    [[nodiscard]] bool IsPlayerStart(std::uint16_t type) {
        return type >= 1 && type <= 4;
    }

    [[nodiscard]] char FrameForState(const Actor& actor) {
        if (actor.kind == ActorKind::Projectile) {
            return ((actor.state_timer >> 2) & 1) != 0 ? 'B' : 'A';
        }
        if (actor.kind == ActorKind::Effect) {
            const std::int32_t frame = actor.state_timer >> 3;
            return static_cast<char>('A' + (frame & 3));
        }
        if (actor.state == AiState::Pain) return 'H';
        if (actor.state == AiState::Dying) {
            const std::int32_t step = actor.state_timer / 7;
            return static_cast<char>('I' + (step > 4 ? 4 : step));
        }
        if (actor.state == AiState::Dead) {
            if (actor.sprite[0] == 'P' && actor.sprite[1] == 'O') return 'L';
            if (actor.sprite[0] == 'S' && actor.sprite[1] == 'P') return 'L';
            if (actor.sprite[0] == 'T' && actor.sprite[1] == 'R') return 'M';
            if (actor.sprite[0] == 'S' && actor.sprite[1] == 'A') return 'N';
            return 'M';
        }
        if (actor.state == AiState::Attack) {
            const std::int32_t step = actor.state_timer / 8;
            return static_cast<char>('E' + (step > 2 ? 2 : step));
        }
        if (actor.state == AiState::Chase) {
            return static_cast<char>('A' + ((actor.frame_timer / 4) & 3));
        }
        return static_cast<char>('A' + ((actor.frame_timer / 8) & 1));
    }

    [[nodiscard]] std::int64_t DistanceSquared(Vec2 a, Vec2 b) {
        const std::int64_t dx = static_cast<std::int64_t>(a.x) - b.x;
        const std::int64_t dy = static_cast<std::int64_t>(a.y) - b.y;
        return dx * dx + dy * dy;
    }

    [[nodiscard]] bool WithinDistance(Vec2 a, Vec2 b, Fixed distance) {
        return DistanceSquared(a, b) <=
               static_cast<std::int64_t>(distance) * distance;
    }

} // namespace

bool Game::Initialise(WadFile& wad, AssetStore& assets, Renderer& renderer) {
    m_wad = &wad;
    m_assets = &assets;
    m_renderer = &renderer;
    m_ready = true;
    ResetTitle();
    return true;
}

void Game::ResetTitle() {
    m_screen = Screen::Title;
    m_menu_index = 0;
    m_pause_index = 0;
    m_quit_requested = false;
    m_automap = false;
    m_message_timer = 0;
    m_message[0] = '\0';
}

void Game::CycleDifficulty(std::int32_t direction) {
    std::int32_t value = static_cast<std::int32_t>(m_difficulty) + direction;
    if (value < 0) value = 4;
    if (value > 4) value = 0;
    m_difficulty = static_cast<Difficulty>(value);
}

void Game::StartNewGame(Difficulty difficulty) {
    m_difficulty = difficulty;
    m_player = Player{};
    m_player.health = 100;
    m_player.armor = 0;
    m_player.ammo[0] = 50;
    m_player.weapons[static_cast<std::size_t>(Weapon::Fist)] = true;
    m_player.weapons[static_cast<std::size_t>(Weapon::Pistol)] = true;
    m_player.weapon = Weapon::Pistol;
    m_player.pending_weapon = Weapon::Pistol;
    m_player.view_height = 41;
    m_level = 1;
    LoadLevel(m_level);
    m_screen = Screen::Playing;
    SetMessage("E1M1 : DEPORTE SUR PHOBOS");
}

void Game::ResetLevelState() {
    for (Actor& actor : m_actors) actor = Actor{};
    for (std::size_t i = 0; i < MAX_LEVEL_LINES; ++i) m_walk_side[i] = 0;
    for (std::size_t i = 0; i < MAX_MAP_SECTORS; ++i) m_secret_seen[i] = false;
    m_killed = 0;
    m_items = 0;
    m_secrets = 0;
    m_total_kills = 0;
    m_total_items = 0;
    m_total_secrets = 0;
    m_damage_flash = 0;
    m_bonus_flash = 0;
    m_player.dead = false;
    m_player.weapon_cooldown = 0;
    m_player.bob = 0;
    m_player.pending_weapon = m_player.weapon;
    m_tick_accumulator = 0;
    m_last_tick_ms = 0;
}

void Game::LoadLevel(std::int32_t level) {
    m_level = level;
    char map_name[5] = {'E', '1', 'M', static_cast<char>('0' + (level % 10)), '\0'};
    if (!m_wad->ReadMap(map_name)) {
        m_screen = Screen::Victory;
        return;
    }
    ResetLevelState();
    if (m_renderer != nullptr) m_renderer->PrepareMap();

    // Cherche d'abord le depart joueur 1.
    bool found_player = false;
    for (std::size_t i = 0; i < m_wad->ThingCount(); ++i) {
        const MapThing& thing = m_wad->Thing(i);
        if (thing.type == 1) {
            m_player.position = Vec2{thing.x, thing.y};
            m_player.angle = static_cast<Angle>(thing.angle);
            m_player.sector = m_wad->SectorAt(m_player.position);
            found_player = true;
            break;
        }
    }
    if (!found_player) {
        for (std::size_t i = 0; i < m_wad->ThingCount(); ++i) {
            const MapThing& thing = m_wad->Thing(i);
            if (IsPlayerStart(thing.type)) {
                m_player.position = Vec2{thing.x, thing.y};
                m_player.angle = static_cast<Angle>(thing.angle);
                m_player.sector = m_wad->SectorAt(m_player.position);
                break;
            }
        }
    }
    if (m_player.sector < 0 && m_wad->SectorCount() > 0) {
        m_player.sector = 0;
        m_player.position = Vec2{m_wad->Vertex(0).x, m_wad->Vertex(0).y};
    }
    m_player.z = SectorFloor(m_player.sector) + FromInt(m_player.view_height);

    for (std::size_t i = 0; i < m_wad->ThingCount(); ++i) {
        SpawnThing(m_wad->Thing(i), true);
    }
    for (std::size_t i = 0; i < m_wad->SectorCount(); ++i) {
        if (m_wad->Sector(i).special == 9) ++m_total_secrets;
    }
    m_player.dead = false;
    m_player.health = m_player.health < 1 ? 100 : m_player.health;
    m_player.pending_weapon = m_player.weapon;

    BasicText<64> title;
    title.Append("E1M");
    title.AppendUnsigned(static_cast<std::uint64_t>(level));
    SetMessage(title.CStr());
}

void Game::SpawnThing(const MapThing& thing, bool first_player_start) {
    (void)first_player_start;
    if (IsPlayerStart(thing.type) || thing.type == 11 || thing.type == 14 ||
        thing.type == 15) {
        return;
    }
    const ThingDef* def = FindDef(thing.type);
    if (def == nullptr) return;

    const std::int32_t index = FindFreeActor();
    if (index < 0) return;
    Actor& actor = m_actors[static_cast<std::size_t>(index)];
    actor = Actor{};
    actor.active = true;
    actor.kind = def->kind;
    actor.behavior = def->behavior;
    actor.item = def->item;
    actor.type = def->type;
    actor.position = Vec2{thing.x, thing.y};
    actor.angle = static_cast<Angle>(thing.angle);
    actor.radius = FromInt(def->radius);
    actor.height = FromInt(def->height);
    actor.health = def->health;
    actor.speed = def->speed;
    actor.damage = def->damage;
    actor.pain_chance = def->pain_chance;
    actor.solid = def->solid != 0;
    actor.shootable = def->shootable != 0;
    actor.count_kill = def->count_kill != 0;
    actor.count_item = def->count_item != 0;
    actor.shadow = def->shadow != 0;
    actor.sector = m_wad->SectorAt(actor.position);
    actor.z = SectorFloor(actor.sector);
    actor.state = AiState::Idle;
    actor.frame_timer = static_cast<std::int32_t>((thing.x ^ thing.y) & 31);
    actor.state_timer = 0;
    actor.lifetime = 0;
    for (std::size_t i = 0; i < 4 && def->sprite[i] != '\0'; ++i) {
        actor.sprite[i] = def->sprite[i];
    }
    actor.sprite[4] = '\0';
    if (actor.count_kill) ++m_total_kills;
    if (actor.count_item) ++m_total_items;
}

std::int32_t Game::FindFreeActor() const {
    for (std::size_t i = 0; i < MAX_ACTORS; ++i) {
        if (!m_actors[i].active) return static_cast<std::int32_t>(i);
    }
    return -1;
}

void Game::SpawnActor(const Actor& actor) {
    const std::int32_t index = FindFreeActor();
    if (index < 0) return;
    m_actors[static_cast<std::size_t>(index)] = actor;
    m_actors[static_cast<std::size_t>(index)].active = true;
    if (actor.count_kill) ++m_total_kills;
    if (actor.count_item) ++m_total_items;
}

} // namespace doom

namespace doom {

namespace {

    [[nodiscard]] bool LineBlocks(const WadFile& wad, const MapLineDef& line,
                                   Fixed clearance) {
        if (line.back < 0) return true;
        const MapSector& front = wad.Sector(static_cast<std::size_t>(wad.Side(
            static_cast<std::size_t>(line.front)).sector));
        const MapSector& back = wad.Sector(static_cast<std::size_t>(wad.Side(
            static_cast<std::size_t>(line.back)).sector));
        const Fixed lower = Max(front.floor_height, back.floor_height);
        const Fixed upper = Min(front.ceil_height, back.ceil_height);
        return upper - lower < clearance;
    }

    /// Distance d'un point a un segment, en unites de carte.
    [[nodiscard]] std::int64_t SegmentDistanceUnits(std::int32_t px,
                                                     std::int32_t py,
                                                     std::int32_t x1,
                                                     std::int32_t y1,
                                                     std::int32_t x2,
                                                     std::int32_t y2) {
        const std::int64_t dx = static_cast<std::int64_t>(x2) - x1;
        const std::int64_t dy = static_cast<std::int64_t>(y2) - y1;
        const std::int64_t length_squared = dx * dx + dy * dy;
        if (length_squared == 0) {
            const std::int64_t ax = static_cast<std::int64_t>(px) - x1;
            const std::int64_t ay = static_cast<std::int64_t>(py) - y1;
            return ax * ax + ay * ay;
        }
        std::int64_t t = (static_cast<std::int64_t>(px) - x1) * dx +
                         (static_cast<std::int64_t>(py) - y1) * dy;
        if (t <= 0) {
            const std::int64_t ax = static_cast<std::int64_t>(px) - x1;
            const std::int64_t ay = static_cast<std::int64_t>(py) - y1;
            return ax * ax + ay * ay;
        }
        if (t >= length_squared) {
            const std::int64_t ax = static_cast<std::int64_t>(px) - x2;
            const std::int64_t ay = static_cast<std::int64_t>(py) - y2;
            return ax * ax + ay * ay;
        }
        const std::int64_t cross = (static_cast<std::int64_t>(px) - x1) * dy -
                                   (static_cast<std::int64_t>(py) - y1) * dx;
        return (cross * cross) / length_squared;
    }

    [[nodiscard]] std::int32_t Units(Fixed value) {
        return value >> 16;
    }

} // namespace

void Game::Tick(std::uint64_t uptime_ms) {
    if (m_screen != Screen::Playing || m_wad == nullptr) return;
    if (m_last_tick_ms == 0) m_last_tick_ms = static_cast<std::int32_t>(uptime_ms);
    std::uint64_t delta = uptime_ms - static_cast<std::uint64_t>(m_last_tick_ms);
    m_last_tick_ms = static_cast<std::int32_t>(uptime_ms);
    if (delta > 120) delta = 120;
    m_tick_accumulator += static_cast<std::int32_t>(delta * 1000u);
    std::int32_t ticks = 0;
    while (m_tick_accumulator >= TIC_US && ticks < 4 && m_screen == Screen::Playing) {
        TickOnce();
        m_tick_accumulator -= TIC_US;
        ++ticks;
    }
    if (m_tick_accumulator > TIC_US * 4) m_tick_accumulator = TIC_US;
}

void Game::TickOnce() {
    if (m_use_requested) {
        m_use_requested = false;
        UseLine();
    }
    if (m_message_timer > 0) --m_message_timer;
    if (m_damage_flash > 0) --m_damage_flash;
    if (m_bonus_flash > 0) --m_bonus_flash;
    if (m_player.invulnerability > 0) --m_player.invulnerability;
    if (m_player.radiation > 0) --m_player.radiation;
    if (m_player.computer_map > 0) --m_player.computer_map;
    if (m_player.berserk > 0) --m_player.berserk;

    MovePlayer();
    UpdateSectors();
    UpdatePlayerWeapon();
    UpdateActors();
    UpdateWalkTriggers();
    CheckPickups();
    CheckSecrets();
    ++m_player.bob;
}

void Game::MovePlayer() {
    if (m_player.health <= 0) return;
    const bool running = m_controls.run;
    const Angle turn_speed = running ? 0x0500 : 0x0300;
    if (m_controls.turn_left) {
        m_player.angle = static_cast<Angle>(m_player.angle + turn_speed);
    }
    if (m_controls.turn_right) {
        m_player.angle = static_cast<Angle>(m_player.angle - turn_speed);
    }

    Fixed forward = 0;
    Fixed strafe = 0;
    if (m_controls.forward && !m_controls.backward) {
        forward = running ? FromInt(7) : FromInt(4);
    } else if (m_controls.backward && !m_controls.forward) {
        forward = running ? -FromInt(5) : -FromInt(3);
    }
    if (m_controls.strafe_left && !m_controls.strafe_right) {
        strafe = running ? -FromInt(5) : -FromInt(3);
    } else if (m_controls.strafe_right && !m_controls.strafe_left) {
        strafe = running ? FromInt(5) : FromInt(3);
    }
    if (forward != 0 && strafe != 0) {
        forward = Mul(forward, FromInt(3)) / 3;
        strafe = Mul(strafe, FromInt(3)) / 3;
    }
    if (forward == 0 && strafe == 0) {
        const Fixed target_z = SectorFloor(m_player.sector) + FromInt(m_player.view_height);
        if (m_player.z < target_z) {
            m_player.z = Min(target_z, m_player.z + FromInt(8));
        } else if (m_player.z > target_z) {
            m_player.z = Max(target_z, m_player.z - FromInt(8));
        }
        return;
    }

    const Vec2 direction{DirX(m_player.angle), DirY(m_player.angle)};
    const Vec2 right{direction.y, -direction.x};
    const Fixed dx = Mul(direction.x, forward) + Mul(right.x, strafe);
    const Fixed dy = Mul(direction.y, forward) + Mul(right.y, strafe);

    const auto try_axis = [this](Fixed move_x, Fixed move_y) {
        const Vec2 candidate{m_player.position.x + move_x,
                             m_player.position.y + move_y};
        const std::int16_t sector = m_wad->SectorAt(candidate);
        if (sector < 0) return;
        const MapSector& current = m_wad->Sector(static_cast<std::size_t>(m_player.sector));
        const MapSector& target = m_wad->Sector(static_cast<std::size_t>(sector));
        if (target.floor_height - current.floor_height > FromInt(24)) return;
        if (target.ceil_height - target.floor_height < FromInt(56)) return;

        const std::int32_t px = Units(candidate.x);
        const std::int32_t py = Units(candidate.y);
        for (std::size_t i = 0; i < m_wad->LineCount(); ++i) {
            const MapLineDef& line = m_wad->Line(i);
            if (!LineBlocks(*m_wad, line, FromInt(56))) continue;
            const MapVertex& v1 = m_wad->Vertex(line.v1);
            const MapVertex& v2 = m_wad->Vertex(line.v2);
            if (SegmentDistanceUnits(px, py, Units(v1.x), Units(v1.y),
                                     Units(v2.x), Units(v2.y)) < 16 * 16) {
                return;
            }
        }
        for (const Actor& actor : m_actors) {
            if (!actor.active || !actor.solid) continue;
            if (WithinDistance(candidate, actor.position,
                               actor.radius + FromInt(16))) {
                return;
            }
        }
        m_player.position = candidate;
        m_player.sector = sector;
    };

    // Deux axes separes : le joueur glisse le long des murs au lieu de rester
    // bloque des qu'un mouvement diagonal touche une arete.
    try_axis(dx, 0);
    try_axis(0, dy);

    const Fixed target_z = SectorFloor(m_player.sector) + FromInt(m_player.view_height);
    if (m_player.z < target_z) {
        m_player.z = Min(target_z, m_player.z + FromInt(8));
    } else if (m_player.z > target_z) {
        m_player.z = Max(target_z, m_player.z - FromInt(8));
    }
}

void Game::UpdateSectors() {
    for (std::size_t i = 0; i < m_wad->SectorCount(); ++i) {
        MapSector& sector = m_wad->Sector(i);
        if (sector.move_direction != 0) {
            const Fixed step = FromInt(sector.move_speed > 0 ? sector.move_speed : 2);
            Fixed& value = sector.kind == 1 ? sector.ceil_height : sector.floor_height;
            if (sector.move_direction > 0) {
                value = Min(sector.target_height, value + step);
            } else {
                value = Max(sector.target_height, value - step);
            }
            if (value == sector.target_height) {
                sector.move_direction = 0;
                if (sector.kind == 1) {
                    if (sector.started == 0) sector.wait_ticks = 150;
                } else if (value < sector.base_floor) {
                    sector.wait_ticks = 105;
                }
            }
        } else if (sector.wait_ticks > 0) {
            --sector.wait_ticks;
            if (sector.wait_ticks == 0) {
                if (sector.kind == 1 && sector.started == 0) {
                    sector.target_height = sector.base_floor;
                    sector.move_direction = -1;
                    sector.move_speed = 2;
                } else if (sector.kind == 2 && sector.floor_height < sector.base_floor) {
                    sector.target_height = sector.base_floor;
                    sector.move_direction = 1;
                    sector.move_speed = 4;
                }
            }
        }
        if (sector.kind == 1 && sector.move_direction < 0 &&
            m_player.sector == static_cast<std::int16_t>(i)) {
            // Ne jamais broyer le joueur dans une porte qui se referme.
            sector.target_height = sector.base_floor + FromInt(72);
            sector.move_direction = 1;
            sector.wait_ticks = 0;
            sector.started = 0;
        }
    }
}

void Game::UpdatePlayerWeapon() {
    if (m_player.weapon_cooldown > 0) --m_player.weapon_cooldown;
    if (m_player.pending_weapon != m_player.weapon) {
        if (m_player.weapon_cooldown <= 0) {
            m_player.weapon = m_player.pending_weapon;
            m_player.weapon_cooldown = 8;
        }
    } else if (m_controls.fire && m_player.weapon_cooldown <= 0 && !m_player.dead) {
        FireWeapon();
    }
}

bool Game::HasAmmo(Weapon weapon) const {
    switch (weapon) {
    case Weapon::Pistol:
    case Weapon::Chaingun:
        return m_player.ammo[0] > 0;
    case Weapon::Shotgun:
        return m_player.ammo[1] > 0;
    case Weapon::RocketLauncher:
        return m_player.ammo[2] > 0;
    case Weapon::Fist:
    case Weapon::Chainsaw:
        return true;
    default:
        return false;
    }
}

std::int32_t Game::CurrentAmmo() const {
    switch (m_player.weapon) {
    case Weapon::Shotgun: return m_player.ammo[1];
    case Weapon::RocketLauncher: return m_player.ammo[2];
    case Weapon::Chaingun:
    case Weapon::Pistol: return m_player.ammo[0];
    default: return 0;
    }
}

void Game::FireWeapon() {
    if (!HasAmmo(m_player.weapon)) {
        SetMessage("PLUS DE MUNITIONS");
        m_player.weapon_cooldown = 12;
        return;
    }
    switch (m_player.weapon) {
    case Weapon::Fist: {
        m_player.weapon_cooldown = 8;
        // Corps a corps : cherche un monstre devant le joueur.
        for (std::size_t i = 0; i < MAX_ACTORS; ++i) {
            Actor& actor = m_actors[i];
            if (!actor.active || actor.kind != ActorKind::Enemy || !actor.shootable) continue;
            if (!WithinDistance(m_player.position, actor.position, FromInt(64))) continue;
            const Angle to = PointToAngle(Vec2{actor.position.x - m_player.position.x,
                                               actor.position.y - m_player.position.y});
            if (AngleNear(to, m_player.angle, 0x2000)) {
                DamageActor(static_cast<std::int32_t>(i), Random(8, 20));
                break;
            }
        }
        break;
    }
    case Weapon::Pistol:
        --m_player.ammo[0];
        m_player.weapon_cooldown = 10;
        FireHitscan(Random(5, 15), 1, 0x0300);
        break;
    case Weapon::Shotgun:
        --m_player.ammo[1];
        m_player.weapon_cooldown = 30;
        FireHitscan(Random(5, 15), 7, 0x1800);
        break;
    case Weapon::Chaingun:
        --m_player.ammo[0];
        m_player.weapon_cooldown = 4;
        FireHitscan(Random(5, 15), 1, 0x0800);
        break;
    case Weapon::RocketLauncher: {
        --m_player.ammo[2];
        m_player.weapon_cooldown = 20;
        SpawnProjectile(m_player.position, m_player.angle, Behavior::PlayerRocket,
                        20, 20);
        break;
    }
    case Weapon::Chainsaw:
        m_player.weapon_cooldown = 4;
        for (std::size_t i = 0; i < MAX_ACTORS; ++i) {
            Actor& actor = m_actors[i];
            if (!actor.active || actor.kind != ActorKind::Enemy || !actor.shootable) continue;
            if (!WithinDistance(m_player.position, actor.position, FromInt(64))) continue;
            const Angle to = PointToAngle(Vec2{actor.position.x - m_player.position.x,
                                               actor.position.y - m_player.position.y});
            if (AngleNear(to, m_player.angle, 0x2000)) {
                DamageActor(static_cast<std::int32_t>(i), Random(10, 20));
                break;
            }
        }
        break;
    default:
        m_player.weapon_cooldown = 10;
        break;
    }
}

void Game::FireHitscan(std::int32_t damage, std::int32_t pellets, Angle spread) {
    for (std::int32_t pellet = 0; pellet < pellets; ++pellet) {
        const Angle angle = static_cast<Angle>(
            m_player.angle + static_cast<Angle>(Random(-static_cast<std::int32_t>(spread),
                                                       static_cast<std::int32_t>(spread))));
        const Vec2 direction{DirX(angle), DirY(angle)};
        std::int32_t best = -1;
        std::int64_t best_distance = 1ll << 50;
        for (std::size_t i = 0; i < MAX_ACTORS; ++i) {
            Actor& actor = m_actors[i];
            if (!actor.active || actor.kind != ActorKind::Enemy || !actor.shootable) continue;
            if (actor.health <= 0) continue;
            const Vec2 delta{actor.position.x - m_player.position.x,
                             actor.position.y - m_player.position.y};
            const Fixed forward = Mul(delta.x, direction.x) + Mul(delta.y, direction.y);
            if (forward <= FromInt(8)) continue;
            const Fixed side = Abs(Mul(delta.x, direction.y) - Mul(delta.y, direction.x));
            if (side > actor.radius + FromInt(6)) continue;
            if (!LineOfSight(m_player.position, actor.position)) continue;
            if (forward < best_distance) {
                best_distance = forward;
                best = static_cast<std::int32_t>(i);
            }
        }
        if (best >= 0) {
            DamageActor(best, damage);
            AddEffect("BLUD", m_actors[static_cast<std::size_t>(best)].position,
                      m_actors[static_cast<std::size_t>(best)].z + FromInt(32), 10, 3);
        }
    }
}

void Game::SpawnProjectile(Vec2 origin, Angle angle, Behavior behavior,
                           std::int32_t speed, std::int32_t damage) {
    const std::int32_t index = FindFreeActor();
    if (index < 0) return;
    Actor& actor = m_actors[static_cast<std::size_t>(index)];
    actor = Actor{};
    actor.active = true;
    actor.kind = ActorKind::Projectile;
    actor.behavior = behavior;
    actor.type = 0;
    actor.position = Vec2{origin.x + Mul(DirX(angle), FromInt(20)),
                          origin.y + Mul(DirY(angle), FromInt(20))};
    actor.velocity = Vec2{Mul(DirX(angle), FromInt(speed)),
                          Mul(DirY(angle), FromInt(speed))};
    actor.angle = angle;
    actor.radius = FromInt(6);
    actor.height = FromInt(8);
    actor.health = 1;
    actor.damage = damage;
    actor.state = AiState::Chase;
    actor.state_timer = 0;
    actor.lifetime = 200;
    actor.sector = m_wad->SectorAt(actor.position);
    actor.z = SectorFloor(actor.sector) + FromInt(32);
    if (behavior == Behavior::ImpFireball) {
        actor.sprite[0] = 'B'; actor.sprite[1] = 'A'; actor.sprite[2] = 'L';
        actor.sprite[3] = '1'; actor.sprite[4] = '\0';
    } else if (behavior == Behavior::BaronFireball) {
        actor.sprite[0] = 'B'; actor.sprite[1] = 'A'; actor.sprite[2] = 'L';
        actor.sprite[3] = '7'; actor.sprite[4] = '\0';
    } else {
        actor.sprite[0] = 'M'; actor.sprite[1] = 'I'; actor.sprite[2] = 'S';
        actor.sprite[3] = 'L'; actor.sprite[4] = '\0';
    }
    if (m_player.invulnerability > 0) actor.owner = -2;
}

void Game::AddEffect(const char* sprite, Vec2 position, Fixed z,
                     std::int32_t lifetime, std::int32_t frames) {
    (void)frames;
    const std::int32_t index = FindFreeActor();
    if (index < 0) return;
    Actor& actor = m_actors[static_cast<std::size_t>(index)];
    actor = Actor{};
    actor.active = true;
    actor.kind = ActorKind::Effect;
    actor.behavior = Behavior::Effect;
    actor.position = position;
    actor.z = z;
    actor.radius = FromInt(8);
    actor.height = FromInt(8);
    actor.state = AiState::Chase;
    actor.lifetime = lifetime;
    for (std::size_t i = 0; i < 4 && sprite[i] != '\0'; ++i) actor.sprite[i] = sprite[i];
    actor.sprite[4] = '\0';
    actor.sector = m_wad->SectorAt(position);
}

void Game::DamageActor(std::int32_t index, std::int32_t damage) {
    if (index < 0 || static_cast<std::size_t>(index) >= MAX_ACTORS) return;
    Actor& actor = m_actors[static_cast<std::size_t>(index)];
    if (!actor.active || actor.kind != ActorKind::Enemy || !actor.shootable) return;
    if (actor.behavior == Behavior::Barrel) {
        ExplodeBarrel(index);
        return;
    }
    actor.health -= damage;
    if (actor.health > 0) {
        if (actor.state != AiState::Dying &&
            Random(0, 255) < actor.pain_chance) {
            actor.state = AiState::Pain;
            actor.state_timer = 0;
        } else {
            actor.state = AiState::Chase;
        }
        return;
    }
    actor.health = 0;
    actor.state = AiState::Dying;
    actor.state_timer = 0;
    actor.solid = false;
    actor.shootable = false;
    if (actor.count_kill) {
        ++m_killed;
        actor.count_kill = false;
    }
}

void Game::ExplodeBarrel(std::int32_t index) {
    if (index < 0 || static_cast<std::size_t>(index) >= MAX_ACTORS) return;
    Actor& barrel = m_actors[static_cast<std::size_t>(index)];
    if (!barrel.active) return;
    const Vec2 position = barrel.position;
    const Fixed z = barrel.z;
    barrel.active = false;
    AddEffect("BEXP", position, z, 18, 5);
    for (std::size_t i = 0; i < MAX_ACTORS; ++i) {
        Actor& actor = m_actors[i];
        if (!actor.active || actor.kind != ActorKind::Enemy || !actor.shootable) continue;
        if (WithinDistance(position, actor.position, FromInt(128))) {
            const std::int32_t damage = Random(20, 80);
            if (actor.behavior == Behavior::Barrel) {
                DamageActor(static_cast<std::int32_t>(i), damage);
            } else {
                DamageActor(static_cast<std::int32_t>(i), damage);
                AddEffect("BLUD", actor.position, actor.z + FromInt(32), 10, 3);
            }
        }
    }
    if (WithinDistance(position, m_player.position, FromInt(128))) {
        DamagePlayer(Random(10, 60));
    }
}

void Game::DamagePlayer(std::int32_t damage) {
    if (m_player.dead || m_player.invulnerability > 0) return;
    if (m_difficulty == Difficulty::TooYoung) damage = damage / 2;
    else if (m_difficulty == Difficulty::NotTooRough) damage = (damage * 3) / 4;
    else if (m_difficulty == Difficulty::UltraViolence) damage = (damage * 5) / 4;
    else if (m_difficulty == Difficulty::Nightmare) damage = (damage * 3) / 2;
    if (damage < 1) damage = 1;

    if (m_player.armor > 0) {
        std::int32_t absorbed = damage / 3;
        if (absorbed > m_player.armor) absorbed = m_player.armor;
        m_player.armor -= absorbed;
        damage -= absorbed;
    }
    m_player.health -= damage;
    m_damage_flash = 10;
    if (m_player.health <= 0) {
        m_player.health = 0;
        Die();
    }
}

void Game::Die() {
    m_player.dead = true;
    m_screen = Screen::Dead;
    SetMessage("VOUS ETES MORT");
    m_controls = Controls{};
}

void Game::RestartLevel() {
    m_player.health = 100;
    m_player.armor = 0;
    m_player.ammo[0] = 50;
    m_player.ammo[1] = 0;
    m_player.ammo[2] = 0;
    m_player.ammo[3] = 0;
    m_player.keys = 0;
    for (bool& weapon : m_player.weapons) weapon = false;
    m_player.weapons[static_cast<std::size_t>(Weapon::Fist)] = true;
    m_player.weapons[static_cast<std::size_t>(Weapon::Pistol)] = true;
    m_player.weapon = Weapon::Pistol;
    m_player.pending_weapon = Weapon::Pistol;
    LoadLevel(m_level);
    m_screen = Screen::Playing;
}

void Game::ApplyItem(const Actor& actor) {
    BasicText<64> message;
    message.Append("VOUS AVEZ TROUVE ");
    const std::int32_t max_bullets = m_player.backpack ? 400 : 200;
    const std::int32_t max_shells = m_player.backpack ? 100 : 50;
    const std::int32_t max_rockets = m_player.backpack ? 100 : 50;
    const std::int32_t max_cells = m_player.backpack ? 600 : 300;
    switch (actor.item) {
    case ItemEffect::Shotgun:
        m_player.weapons[static_cast<std::size_t>(Weapon::Shotgun)] = true;
        m_player.pending_weapon = Weapon::Shotgun;
        message.Append("UN FUSIL A POMPE");
        break;
    case ItemEffect::Chaingun:
        m_player.weapons[static_cast<std::size_t>(Weapon::Chaingun)] = true;
        m_player.pending_weapon = Weapon::Chaingun;
        message.Append("UNE MITRAILLEUSE");
        break;
    case ItemEffect::RocketLauncher:
        m_player.weapons[static_cast<std::size_t>(Weapon::RocketLauncher)] = true;
        m_player.pending_weapon = Weapon::RocketLauncher;
        message.Append("UN LANCE-ROQUETTES");
        break;
    case ItemEffect::Chainsaw:
        m_player.weapons[static_cast<std::size_t>(Weapon::Chainsaw)] = true;
        m_player.pending_weapon = Weapon::Chainsaw;
        message.Append("UNE TRONCONNEUSE");
        break;
    case ItemEffect::Bullets:
        m_player.ammo[0] = Clamp(m_player.ammo[0] + 10, 0, max_bullets);
        message.Append("DES BALLES");
        break;
    case ItemEffect::Shells:
        m_player.ammo[1] = Clamp(m_player.ammo[1] + 4, 0, max_shells);
        message.Append("DES CARTOUCHES");
        break;
    case ItemEffect::Rockets:
        m_player.ammo[2] = Clamp(m_player.ammo[2] + 1, 0, max_rockets);
        message.Append("UNE ROQUETTE");
        break;
    case ItemEffect::Cells:
        m_player.ammo[3] = Clamp(m_player.ammo[3] + 20, 0, max_cells);
        message.Append("UNE CELLULE D'ENERGIE");
        break;
    case ItemEffect::HealthBonus:
        m_player.health = Clamp(m_player.health + 1, 0, 200);
        message.Append("UN BONUS DE SANTE");
        break;
    case ItemEffect::Stimpack:
        m_player.health = Clamp(m_player.health + 10, 0, 100);
        message.Append("UN STIMPACK");
        break;
    case ItemEffect::Medikit:
        m_player.health = Clamp(m_player.health + 25, 0, 100);
        message.Append("UN MEDIKIT");
        break;
    case ItemEffect::ArmorBonus:
        m_player.armor = Clamp(m_player.armor + 1, 0, 200);
        m_player.armor_class = m_player.armor_class < 1 ? 1 : m_player.armor_class;
        message.Append("UN BONUS D'ARMURE");
        break;
    case ItemEffect::GreenArmor:
        if (m_player.armor < 100) {
            m_player.armor = 100;
            m_player.armor_class = 1;
        }
        message.Append("UNE ARMURE");
        break;
    case ItemEffect::BlueArmor:
        if (m_player.armor < 200) {
            m_player.armor = 200;
            m_player.armor_class = 2;
        }
        message.Append("UNE ARMURE LOURDE");
        break;
    case ItemEffect::Soulsphere:
        m_player.health = Clamp(m_player.health + 100, 0, 200);
        message.Append("UNE SPHERE D'AMES");
        break;
    case ItemEffect::Megasphere:
        m_player.health = 200;
        m_player.armor = 200;
        m_player.armor_class = 2;
        message.Append("UNE MEGASPHERE");
        break;
    case ItemEffect::BlueKey:
        m_player.keys = static_cast<std::uint8_t>(m_player.keys | 1u);
        message.Append("LA CARTE BLEUE");
        break;
    case ItemEffect::YellowKey:
        m_player.keys = static_cast<std::uint8_t>(m_player.keys | 2u);
        message.Append("LA CARTE JAUNE");
        break;
    case ItemEffect::RedKey:
        m_player.keys = static_cast<std::uint8_t>(m_player.keys | 4u);
        message.Append("LA CARTE ROUGE");
        break;
    case ItemEffect::Backpack:
        m_player.backpack = true;
        m_player.ammo[0] = Clamp(m_player.ammo[0] + 10, 0, 400);
        message.Append("UN SAC A DOS");
        break;
    case ItemEffect::Berserk:
        m_player.berserk = 1050;
        if (m_player.health < 100) m_player.health = 100;
        m_player.weapons[static_cast<std::size_t>(Weapon::Fist)] = true;
        message.Append("UN PACK DE BERSERK");
        break;
    case ItemEffect::RadiationSuit:
        m_player.radiation = 1050;
        message.Append("UNE COMBINAISON ANTI-RADIATIONS");
        break;
    case ItemEffect::ComputerMap:
        m_player.computer_map = 1050;
        message.Append("UNE CARTE INFORMATIQUE");
        break;
    case ItemEffect::Invulnerability:
        m_player.invulnerability = 1050;
        message.Append("UNE SPHERE D'INVULNERABILITE");
        break;
    default:
        message.Append("UN OBJET");
        break;
    }
    SetMessage(message.CStr());
    m_bonus_flash = 6;
}

void Game::CheckPickups() {
    for (Actor& actor : m_actors) {
        if (!actor.active || actor.kind != ActorKind::Item) continue;
        if (!WithinDistance(m_player.position, actor.position, FromInt(24))) continue;
        if (Abs(actor.z - SectorFloor(m_player.sector)) > FromInt(32)) continue;
        ApplyItem(actor);
        actor.active = false;
        if (actor.count_item) ++m_items;
    }
}

void Game::CheckSecrets() {
    if (m_player.sector < 0 ||
        static_cast<std::size_t>(m_player.sector) >= m_wad->SectorCount()) {
        return;
    }
    const std::size_t sector = static_cast<std::size_t>(m_player.sector);
    if (m_wad->Sector(sector).special == 9 && !m_secret_seen[sector]) {
        m_secret_seen[sector] = true;
        ++m_secrets;
        SetMessage("VOUS AVEZ TROUVE UN SECTEUR SECRET");
    }
}

void Game::UpdateWalkTriggers() {
    const std::int32_t px = Units(m_player.position.x);
    const std::int32_t py = Units(m_player.position.y);
    for (std::size_t i = 0; i < m_wad->LineCount() && i < MAX_LEVEL_LINES; ++i) {
        const MapLineDef& line = m_wad->Line(i);
        if (!WalkoverSpecial(line.special)) continue;
        const MapVertex& v1 = m_wad->Vertex(line.v1);
        const MapVertex& v2 = m_wad->Vertex(line.v2);
        const std::int64_t distance = SegmentDistanceUnits(
            px, py, Units(v1.x), Units(v1.y), Units(v2.x), Units(v2.y));
        if (distance > 128 * 128) continue;
        const std::int32_t cross =
            (Units(line.dx)) * (py - Units(v1.y)) -
            (Units(line.dy)) * (px - Units(v1.x));
        if (cross == 0) continue;
        const std::int8_t side = static_cast<std::int8_t>(cross > 0 ? 1 : -1);
        if (m_walk_side[i] == 0) {
            m_walk_side[i] = side;
            continue;
        }
        if (m_walk_side[i] == side) continue;
        m_walk_side[i] = side;
        if (distance > 64 * 64) continue;
        if (line.special == 2 || line.special == 90 || line.special == 103) {
            OpenDoor(line.tag, true, 0);
        } else if (line.special == 88 || line.special == 62) {
            ActivateLift(line.tag);
        } else if (line.special == 52 || line.special == 124) {
            FinishLevel();
            return;
        }
    }
}

void Game::UpdateActors() {
    for (std::size_t i = 0; i < MAX_ACTORS; ++i) {
        Actor& actor = m_actors[i];
        if (!actor.active) continue;

        if (actor.kind == ActorKind::Effect) {
            ++actor.state_timer;
            --actor.lifetime;
            if (actor.lifetime <= 0) actor.active = false;
            continue;
        }

        if (actor.kind == ActorKind::Projectile) {
            ++actor.state_timer;
            --actor.lifetime;
            if (actor.lifetime <= 0) {
                actor.active = false;
                continue;
            }
            const Vec2 old = actor.position;
            const Vec2 next{old.x + actor.velocity.x, old.y + actor.velocity.y};
            if (BlockedSegment(old, next)) {
                if (actor.behavior == Behavior::PlayerRocket) {
                    AddEffect("BEXP", old, actor.z, 18, 5);
                    if (WithinDistance(old, m_player.position, FromInt(128)) &&
                        WithinDistance(old, m_player.position, FromInt(96))) {
                        // Une roquette tiree trop pres blesse aussi le joueur.
                    }
                    for (Actor& other : m_actors) {
                        if (!other.active || other.kind != ActorKind::Enemy ||
                            !other.shootable) continue;
                        if (WithinDistance(old, other.position, FromInt(128))) {
                            DamageActor(static_cast<std::int32_t>(&other - m_actors),
                                        Random(20, 80));
                        }
                    }
                } else {
                    AddEffect("BEXP", old, actor.z, 12, 4);
                }
                actor.active = false;
                continue;
            }
            actor.position = next;
            actor.sector = m_wad->SectorAt(actor.position);
            actor.z = SectorFloor(actor.sector) + FromInt(32);
            if (actor.behavior == Behavior::ImpFireball ||
                actor.behavior == Behavior::BaronFireball) {
                if (WithinDistance(actor.position, m_player.position,
                                   FromInt(20))) {
                    DamagePlayer(Random(5, actor.damage > 0 ? actor.damage : 24));
                    actor.active = false;
                }
            } else if (actor.behavior == Behavior::PlayerRocket) {
                for (std::size_t j = 0; j < MAX_ACTORS; ++j) {
                    if (j == i) continue;
                    Actor& other = m_actors[j];
                    if (!other.active || other.kind != ActorKind::Enemy ||
                        !other.shootable) continue;
                    if (!WithinDistance(actor.position, other.position,
                                        other.radius + FromInt(8))) continue;
                    AddEffect("BEXP", actor.position, actor.z, 18, 5);
                    for (std::size_t k = 0; k < MAX_ACTORS; ++k) {
                        Actor& victim = m_actors[k];
                        if (!victim.active || victim.kind != ActorKind::Enemy ||
                            !victim.shootable) continue;
                        if (WithinDistance(actor.position, victim.position,
                                           FromInt(128))) {
                            DamageActor(static_cast<std::int32_t>(k), Random(20, 100));
                        }
                    }
                    actor.active = false;
                    break;
                }
            }
            continue;
        }

        if (actor.kind == ActorKind::Enemy) {
            if (actor.state == AiState::Dead) continue;
            if (actor.state == AiState::Dying) {
                ++actor.state_timer;
                if (actor.state_timer > 36) {
                    actor.state = AiState::Dead;
                    actor.state_timer = 0;
                }
                continue;
            }
            if (m_player.dead) continue;
            const Vec2 to_player{m_player.position.x - actor.position.x,
                                 m_player.position.y - actor.position.y};
            const std::int32_t distance = static_cast<std::int32_t>(ToInt(
                Length2D(Vec2{to_player.x, to_player.y})));
            const bool sees = distance < 1400 &&
                              LineOfSight(actor.position, m_player.position);

            if (actor.state == AiState::Pain) {
                ++actor.state_timer;
                if (actor.state_timer > 8) {
                    actor.state = AiState::Chase;
                    actor.state_timer = 0;
                }
                continue;
            }

            if (actor.state == AiState::Idle) {
                ++actor.frame_timer;
                if (sees && distance < 1100) {
                    actor.state = AiState::Chase;
                    actor.state_timer = 0;
                    actor.frame_timer = 0;
                }
                continue;
            }

            if (actor.state == AiState::Attack) {
                ++actor.state_timer;
                if (actor.state_timer == 10 && sees && !m_player.dead) {
                    const Angle to = PointToAngle(to_player);
                    if (actor.behavior == Behavior::Zombie ||
                        actor.behavior == Behavior::ShotgunGuy) {
                        if (AngleNear(to, actor.angle, 0x2000) &&
                            distance < 900) {
                            std::int32_t damage = Random(3, 15);
                            if (actor.behavior == Behavior::ShotgunGuy) {
                                damage *= 3;
                            }
                            DamagePlayer(damage);
                        }
                    } else if (actor.behavior == Behavior::Imp) {
                        SpawnProjectile(actor.position, to, Behavior::ImpFireball,
                                        10, 24);
                    } else if (actor.behavior == Behavior::Baron) {
                        SpawnProjectile(actor.position, to, Behavior::BaronFireball,
                                        14, 32);
                    } else if (actor.behavior == Behavior::Demon &&
                               distance < 72) {
                        DamagePlayer(Random(4, 16));
                    }
                }
                if (actor.state_timer > 24) {
                    actor.state = AiState::Chase;
                    actor.state_timer = Random(8, 24);
                }
                continue;
            }

            // Poursuite.
            ++actor.frame_timer;
            if (sees) {
                actor.angle = PointToAngle(to_player);
            }
            actor.state_timer--;
            if (actor.state_timer <= 0 && sees) {
                const std::int32_t range =
                    actor.behavior == Behavior::Demon ? 72 : 900;
                if (distance <= range) {
                    actor.state = AiState::Attack;
                    actor.state_timer = 0;
                    actor.frame_timer = 0;
                    continue;
                }
            }
            if (distance > 72) {
                const Fixed speed = FromInt(actor.speed > 0 ? actor.speed : 4);
                const Vec2 direction{DirX(actor.angle), DirY(actor.angle)};
                const Fixed dx = Mul(direction.x, speed);
                const Fixed dy = Mul(direction.y, speed);
                const auto try_axis = [this, &actor](Fixed mx, Fixed my) {
                    const Vec2 candidate{actor.position.x + mx,
                                         actor.position.y + my};
                    const std::int16_t sector = m_wad->SectorAt(candidate);
                    if (sector < 0) return;
                    const MapSector& target =
                        m_wad->Sector(static_cast<std::size_t>(sector));
                    const MapSector& current =
                        m_wad->Sector(static_cast<std::size_t>(actor.sector));
                    if (target.floor_height - current.floor_height > FromInt(24)) return;
                    if (target.ceil_height - target.floor_height < actor.height) return;
                    const std::int32_t px = Units(candidate.x);
                    const std::int32_t py = Units(candidate.y);
                    const std::int32_t radius = Units(actor.radius);
                    for (std::size_t line_index = 0;
                         line_index < m_wad->LineCount(); ++line_index) {
                        const MapLineDef& line = m_wad->Line(line_index);
                        if (!LineBlocks(*m_wad, line, actor.height)) continue;
                        const MapVertex& v1 = m_wad->Vertex(line.v1);
                        const MapVertex& v2 = m_wad->Vertex(line.v2);
                        if (SegmentDistanceUnits(px, py, Units(v1.x), Units(v1.y),
                                                 Units(v2.x), Units(v2.y)) <
                            static_cast<std::int64_t>(radius) * radius) {
                            return;
                        }
                    }
                    if (WithinDistance(candidate, m_player.position,
                                       actor.radius + FromInt(16))) {
                        return;
                    }
                    actor.position = candidate;
                    actor.sector = sector;
                    actor.z = SectorFloor(sector);
                };
                try_axis(dx, 0);
                try_axis(0, dy);
            }
        }
    }
}

} // namespace doom

namespace doom {

bool Game::BlockedSegment(Vec2 from, Vec2 to) const {
    if (m_wad == nullptr) return true;
    const std::int64_t ax = Units(from.x), ay = Units(from.y);
    const std::int64_t bx = Units(to.x), by = Units(to.y);
    const std::int64_t abx = bx - ax, aby = by - ay;
    if (abx == 0 && aby == 0) return false;
    for (std::size_t i = 0; i < m_wad->LineCount(); ++i) {
        const MapLineDef& line = m_wad->Line(i);
        if (!LineBlocks(*m_wad, line, FromInt(40))) continue;
        const MapVertex& v1 = m_wad->Vertex(line.v1);
        const MapVertex& v2 = m_wad->Vertex(line.v2);
        const std::int64_t cx = Units(v1.x), cy = Units(v1.y);
        const std::int64_t dx = Units(v2.x), dy = Units(v2.y);
        const std::int64_t cdx = dx - cx, cdy = dy - cy;
        const std::int64_t denom = abx * cdy - aby * cdx;
        if (denom == 0) continue;
        const std::int64_t t = ((cx - ax) * cdy - (cy - ay) * cdx);
        const std::int64_t u = ((cx - ax) * aby - (cy - ay) * abx);
        if (denom > 0) {
            if (t <= 0 || t >= denom || u <= 0 || u >= denom) continue;
        } else {
            if (t >= 0 || t <= denom || u >= 0 || u <= denom) continue;
        }
        return true;
    }
    return false;
}

bool Game::LineOfSight(Vec2 from, Vec2 to) const {
    return !BlockedSegment(from, to);
}

bool Game::SectorCanStand(std::int16_t sector) const {
    if (sector < 0 || static_cast<std::size_t>(sector) >= m_wad->SectorCount()) {
        return false;
    }
    const MapSector& target = m_wad->Sector(static_cast<std::size_t>(sector));
    const MapSector& current = m_wad->Sector(static_cast<std::size_t>(m_player.sector));
    if (target.floor_height - current.floor_height > FromInt(24)) return false;
    return target.ceil_height - target.floor_height >= FromInt(56);
}

bool Game::ActorBlocked(const Actor& actor, Vec2 from, Vec2 to) const {
    (void)from;
    const std::int16_t sector = m_wad->SectorAt(to);
    if (sector < 0) return true;
    const MapSector& target = m_wad->Sector(static_cast<std::size_t>(sector));
    if (target.ceil_height - target.floor_height < actor.height) return true;
    const std::int32_t px = Units(to.x);
    const std::int32_t py = Units(to.y);
    const std::int32_t radius = Units(actor.radius);
    for (std::size_t i = 0; i < m_wad->LineCount(); ++i) {
        const MapLineDef& line = m_wad->Line(i);
        if (!LineBlocks(*m_wad, line, actor.height)) continue;
        const MapVertex& v1 = m_wad->Vertex(line.v1);
        const MapVertex& v2 = m_wad->Vertex(line.v2);
        if (SegmentDistanceUnits(px, py, Units(v1.x), Units(v1.y),
                                 Units(v2.x), Units(v2.y)) <
            static_cast<std::int64_t>(radius) * radius) {
            return true;
        }
    }
    return false;
}

std::int32_t Game::SectorFloor(std::int16_t sector) const {
    if (sector < 0 || static_cast<std::size_t>(sector) >= m_wad->SectorCount()) {
        return 0;
    }
    return m_wad->Sector(static_cast<std::size_t>(sector)).floor_height;
}

std::int32_t Game::SectorCeiling(std::int16_t sector) const {
    if (sector < 0 || static_cast<std::size_t>(sector) >= m_wad->SectorCount()) {
        return FromInt(128);
    }
    return m_wad->Sector(static_cast<std::size_t>(sector)).ceil_height;
}

bool Game::WalkoverSpecial(std::uint16_t special) const {
    return special == 2 || special == 3 || special == 4 || special == 5 ||
           special == 6 || special == 7 || special == 8 || special == 9 ||
           special == 10 || special == 11 || special == 12 || special == 13 ||
           special == 14 || special == 16 || special == 17 || special == 18 ||
           special == 19 || special == 20 || special == 21 || special == 22 ||
           special == 23 || special == 24 || special == 25 || special == 26 ||
           special == 27 || special == 28 || special == 29 || special == 30 ||
           special == 31 || special == 32 || special == 33 || special == 34 ||
           special == 35 || special == 36 || special == 37 || special == 38 ||
           special == 39 || special == 40 || special == 41 || special == 44 ||
           special == 45 || special == 46 || special == 47 || special == 48 ||
           special == 49 || special == 50 || special == 51 || special == 52 ||
           special == 53 || special == 54 || special == 55 || special == 56 ||
           special == 57 || special == 58 || special == 59 || special == 60 ||
           special == 61 || special == 62 || special == 63 || special == 64 ||
           special == 65 || special == 66 || special == 67 || special == 68 ||
           special == 69 || special == 70 || special == 71 || special == 72 ||
           special == 73 || special == 74 || special == 75 || special == 76 ||
           special == 77 || special == 78 || special == 79 || special == 80 ||
           special == 81 || special == 82 || special == 83 || special == 84 ||
           special == 85 || special == 86 || special == 87 || special == 88 ||
           special == 89 || special == 90 || special == 91 || special == 92 ||
           special == 93 || special == 94 || special == 95 || special == 96 ||
           special == 97 || special == 98 || special == 99 || special == 100 ||
           special == 101 || special == 102 || special == 103 || special == 104 ||
           special == 105 || special == 106 || special == 107 || special == 108 ||
           special == 109 || special == 110 || special == 111 || special == 112 ||
           special == 113 || special == 114 || special == 115 || special == 116 ||
           special == 117 || special == 118 || special == 119 || special == 120 ||
           special == 121 || special == 122 || special == 123 || special == 124;
}

bool Game::UseSpecial(std::uint16_t special) const {
    return special == 1 || special == 11 || special == 26 || special == 27 ||
           special == 28 || special == 31 || special == 32 || special == 33 ||
           special == 34 || special == 117 || special == 118;
}

std::int32_t Game::FindNearestUseLine() const {
    const std::int32_t px = Units(m_player.position.x);
    const std::int32_t py = Units(m_player.position.y);
    std::int32_t best = -1;
    std::int64_t best_distance = 1ll << 50;
    for (std::size_t i = 0; i < m_wad->LineCount(); ++i) {
        const MapLineDef& line = m_wad->Line(i);
        if (!UseSpecial(line.special)) continue;
        const MapVertex& v1 = m_wad->Vertex(line.v1);
        const MapVertex& v2 = m_wad->Vertex(line.v2);
        const std::int64_t distance = SegmentDistanceUnits(
            px, py, Units(v1.x), Units(v1.y), Units(v2.x), Units(v2.y));
        if (distance > 80 * 80) continue;
        const Vec2 center{(v1.x + v2.x) / 2, (v1.y + v2.y) / 2};
        const Angle angle = PointToAngle(Vec2{center.x - m_player.position.x,
                                              center.y - m_player.position.y});
        if (!AngleNear(angle, m_player.angle, 0x3000)) continue;
        if (distance < best_distance) {
            best_distance = distance;
            best = static_cast<std::int32_t>(i);
        }
    }
    return best;
}

void Game::UseLine() {
    const std::int32_t index = FindNearestUseLine();
    if (index < 0) {
        SetMessage("RIEN A OUVRIR");
        return;
    }
    const MapLineDef& line = m_wad->Line(static_cast<std::size_t>(index));
    if (line.special == 11) {
        FinishLevel();
        return;
    }
    std::uint8_t required_key = 0;
    if (line.special == 26 || line.special == 32) required_key = 1;
    if (line.special == 27) required_key = 2;
    if (line.special == 28) required_key = 4;
    if (required_key != 0 && (m_player.keys & required_key) == 0) {
        SetMessage("IL FAUT UNE CARTE POUR CETTE PORTE");
        return;
    }
    const bool stay = line.special == 31 || line.special == 32 ||
                      line.special == 33 || line.special == 34 ||
                      line.special == 117 || line.special == 118;
    if (line.tag == 0 && line.back >= 0) {
        OpenDoorSector(m_wad->Side(static_cast<std::size_t>(line.back)).sector, stay);
    } else {
        OpenDoor(line.tag, stay, required_key);
    }
}

void Game::OpenDoor(std::uint16_t tag, bool stay_open, std::uint8_t key) {
    (void)key;
    bool opened = false;
    for (std::size_t i = 0; i < m_wad->SectorCount(); ++i) {
        if (static_cast<std::uint16_t>(m_wad->Sector(i).tag) != tag) continue;
        OpenDoorSector(static_cast<std::int16_t>(i), stay_open);
        opened = true;
    }
    if (!opened) SetMessage("PORTE INTROUVABLE");
}

void Game::OpenDoorSector(std::int16_t sector_index, bool stay_open) {
    if (sector_index < 0 ||
        static_cast<std::size_t>(sector_index) >= m_wad->SectorCount()) {
        return;
    }
    MapSector& door = m_wad->Sector(static_cast<std::size_t>(sector_index));
    Fixed lowest = FromInt(1024);
    bool found = false;
    for (std::size_t i = 0; i < door.line_count; ++i) {
        const std::uint16_t line_index = m_wad->SectorLine(
            static_cast<std::size_t>(sector_index), i);
        const std::int16_t other = m_wad->OtherSector(line_index, sector_index);
        if (other < 0) continue;
        const Fixed ceiling = SectorCeiling(other);
        if (!found || ceiling < lowest) {
            lowest = ceiling;
            found = true;
        }
    }
    Fixed target = found ? lowest - FromInt(4) : door.base_ceil + FromInt(64);
    if (target < door.floor_height + FromInt(56)) {
        target = door.floor_height + FromInt(56);
    }
    if (door.ceil_height >= target - FromInt(1)) return;
    door.kind = 1;
    door.started = stay_open ? 1 : 0;
    door.target_height = target;
    door.move_direction = 1;
    door.move_speed = 2;
    door.wait_ticks = 0;
    SetMessage("LA PORTE S'OUVRE");
}

void Game::ActivateLift(std::uint16_t tag) {
    bool found = false;
    for (std::size_t i = 0; i < m_wad->SectorCount(); ++i) {
        MapSector& sector = m_wad->Sector(i);
        if (static_cast<std::uint16_t>(sector.tag) != tag) continue;
        sector.kind = 2;
        sector.started = 0;
        sector.target_height = sector.base_floor - FromInt(64);
        if (sector.target_height < sector.base_floor - FromInt(128)) {
            sector.target_height = sector.base_floor - FromInt(64);
        }
        sector.move_direction = -1;
        sector.move_speed = 4;
        sector.wait_ticks = 0;
        found = true;
    }
    if (found) SetMessage("L'ASCENSEUR DESCEND");
}

void Game::FinishLevel() {
    if (m_screen != Screen::Playing) return;
    m_screen = Screen::Intermission;
    m_controls = Controls{};
    m_player.dead = false;
    SetMessage("NIVEAU TERMINE");
}

void Game::NextLevel() {
    if (m_level >= 9) {
        m_screen = Screen::Victory;
        return;
    }
    ++m_level;
    LoadLevel(m_level);
    m_screen = Screen::Playing;
    m_last_tick_ms = 0;
    m_tick_accumulator = 0;
}

std::int32_t Game::Random(std::int32_t low, std::int32_t high) {
    if (high < low) {
        const std::int32_t swap = low;
        low = high;
        high = swap;
    }
    const std::uint32_t span = static_cast<std::uint32_t>(high - low + 1);
    return low + static_cast<std::int32_t>(NextRandom() % span);
}

std::uint32_t Game::NextRandom() {
    m_random = m_random * 1664525u + 1013904223u;
    return m_random >> 8;
}

void Game::SetMessage(const char* text) {
    std::size_t length = 0;
    while (text != nullptr && text[length] != '\0' && length + 1 < sizeof(m_message)) {
        m_message[length] = text[length];
        ++length;
    }
    m_message[length] = '\0';
    m_message_timer = 140;
}

const char* Game::WeaponName(Weapon weapon) const {
    switch (weapon) {
    case Weapon::Fist: return "POINGS";
    case Weapon::Pistol: return "PISTOLET";
    case Weapon::Shotgun: return "FUSIL";
    case Weapon::Chaingun: return "MITRAILLEUSE";
    case Weapon::RocketLauncher: return "ROQUETTES";
    case Weapon::Chainsaw: return "TRONCONNEUSE";
    default: return "";
    }
}

void Game::SelectWeapon(Weapon weapon) {
    if (weapon == Weapon::Count) return;
    if (!m_player.weapons[static_cast<std::size_t>(weapon)]) {
        SetMessage("ARME NON POSSEDEE");
        return;
    }
    m_player.pending_weapon = weapon;
    m_player.weapon_cooldown = m_player.weapon_cooldown > 0
                                   ? m_player.weapon_cooldown
                                   : 6;
}

void Game::NextWeapon() {
    const std::int32_t current = static_cast<std::int32_t>(m_player.weapon);
    for (std::int32_t offset = 1; offset < static_cast<std::int32_t>(Weapon::Count);
         ++offset) {
        const std::int32_t candidate =
            (current + offset) % static_cast<std::int32_t>(Weapon::Count);
        if (m_player.weapons[static_cast<std::size_t>(candidate)]) {
            SelectWeapon(static_cast<Weapon>(candidate));
            return;
        }
    }
}

void Game::MenuUp() {
    if (m_screen == Screen::Title) {
        m_menu_index = (m_menu_index + 3) % 4;
    } else if (m_screen == Screen::Paused) {
        m_pause_index = (m_pause_index + 2) % 3;
    }
}

void Game::MenuDown() {
    if (m_screen == Screen::Title) {
        m_menu_index = (m_menu_index + 1) % 4;
    } else if (m_screen == Screen::Paused) {
        m_pause_index = (m_pause_index + 1) % 3;
    }
}

void Game::PressEnter() {
    switch (m_screen) {
    case Screen::Title:
        if (m_menu_index == 0) {
            StartNewGame(m_difficulty);
        } else if (m_menu_index == 1) {
            CycleDifficulty(1);
        } else if (m_menu_index == 2) {
            m_screen = Screen::Help;
        } else {
            m_quit_requested = true;
        }
        break;
    case Screen::Help:
        m_screen = Screen::Title;
        break;
    case Screen::Paused:
        if (m_pause_index == 0) {
            m_screen = Screen::Playing;
            m_last_tick_ms = 0;
            m_tick_accumulator = 0;
        } else if (m_pause_index == 1) {
            RestartLevel();
        } else {
            ResetTitle();
        }
        break;
    case Screen::Dead:
        RestartLevel();
        break;
    case Screen::Intermission:
        NextLevel();
        break;
    case Screen::Victory:
        ResetTitle();
        break;
    case Screen::Playing:
        break;
    }
}

void Game::PressEscape() {
    switch (m_screen) {
    case Screen::Playing:
        m_screen = Screen::Paused;
        m_pause_index = 0;
        m_controls = Controls{};
        break;
    case Screen::Paused:
        m_screen = Screen::Playing;
        m_last_tick_ms = 0;
        m_tick_accumulator = 0;
        break;
    case Screen::Help:
        m_screen = Screen::Title;
        break;
    case Screen::Title:
        m_quit_requested = true;
        break;
    case Screen::Dead:
    case Screen::Intermission:
    case Screen::Victory:
        ResetTitle();
        break;
    }
}

} // namespace doom

namespace doom {

namespace {

    const char* DifficultyName(Difficulty difficulty) {
        switch (difficulty) {
        case Difficulty::TooYoung: return "JE M'EN FICHE";
        case Difficulty::NotTooRough: return "PAS TROP DUR";
        case Difficulty::HurtMePlenty: return "DOULEUR MODEREE";
        case Difficulty::UltraViolence: return "ULTRA-VIOLENCE";
        case Difficulty::Nightmare: return "CAUCHEMAR";
        default: return "";
        }
    }

    constexpr std::uint32_t WHITE = 0xE6EAF0u;
    constexpr std::uint32_t YELLOW = 0xF2B84Bu;
    constexpr std::uint32_t RED = 0xE5645Bu;
    constexpr std::uint32_t DIM = 0x9AA5B5u;

} // namespace

void Game::Draw(aura::gfx::Canvas& output) {
    if (!m_ready || m_renderer == nullptr) return;
    Canvas frame(m_renderer->Frame(), VIEW_WIDTH, FRAME_HEIGHT, VIEW_WIDTH);

    switch (m_screen) {
    case Screen::Title:
        DrawTitle(frame);
        break;
    case Screen::Help:
        DrawHelp(frame);
        break;
    case Screen::Victory:
        DrawIntermission(frame);
        break;
    case Screen::Intermission:
        DrawIntermission(frame);
        break;
    case Screen::Dead:
    case Screen::Paused:
    case Screen::Playing:
        if (m_automap && m_screen == Screen::Playing) {
            DrawAutomap(frame);
        } else {
            DrawWorld();
            if (m_screen == Screen::Playing && !m_player.dead) DrawWeapon();
        }
        DrawStatusBar(frame);
        if (m_screen == Screen::Paused) DrawPause(frame);
        if (m_screen == Screen::Dead) {
            frame.FillRectBlend(gfx::Rect<std::int32_t>{0, 0, 320, 200},
                                Color::Rgba(120, 0, 0, 120));
            DrawOverlayText(frame, "VOUS ETES MORT", 72, RED, 2);
            DrawOverlayText(frame, "ENTREE POUR RECOMMENCER", 112, WHITE, 1);
            DrawOverlayText(frame, "ECHAP POUR LE MENU", 132, DIM, 1);
        } else if (m_screen == Screen::Playing) {
            if (m_message_timer > 0 && m_message[0] != '\0') {
                const std::int32_t width = Canvas::TextWidth(m_message, 1);
                frame.DrawText((VIEW_WIDTH - width) / 2 + 1, 147, m_message,
                               Color::Rgb(0x000000));
                frame.DrawText((VIEW_WIDTH - width) / 2, 146, m_message,
                               Color::Rgb(YELLOW));
            }
            if (m_damage_flash > 0) {
                frame.FillRectBlend(gfx::Rect<std::int32_t>{0, 0, 320, 168},
                                    Color::Rgba(190, 0, 0,
                                                static_cast<std::uint8_t>(m_damage_flash * 8)));
            }
            if (m_bonus_flash > 0) {
                frame.FillRectBlend(gfx::Rect<std::int32_t>{0, 0, 320, 168},
                                    Color::Rgba(200, 170, 0,
                                                static_cast<std::uint8_t>(m_bonus_flash * 5)));
            }
        }
        break;
    }

    if (output.Width() <= 0 || output.Height() <= 0) return;
    std::int32_t width = output.Width();
    std::int32_t height = output.Height();
    std::int32_t draw_width = width;
    std::int32_t draw_height = (width * FRAME_HEIGHT) / VIEW_WIDTH;
    if (draw_height > height) {
        draw_height = height;
        draw_width = (height * VIEW_WIDTH) / FRAME_HEIGHT;
    }
    const std::int32_t x = (width - draw_width) / 2;
    const std::int32_t y = (height - draw_height) / 2;
    output.FillRect(gfx::Rect<std::int32_t>{0, 0, width, height},
                    Color::Rgb(0x000000));
    output.DrawPixels(m_renderer->Frame(), VIEW_WIDTH, FRAME_HEIGHT,
                      gfx::Rect<std::int32_t>{x, y, draw_width, draw_height},
                      VIEW_WIDTH, gfx::ScaleMode::Nearest);
}

void Game::DrawWorld() {
    const bool moving = m_controls.forward || m_controls.backward ||
                        m_controls.strafe_left || m_controls.strafe_right;
    Fixed bob = 0;
    if (moving) {
        bob = Mul(SinQ16(static_cast<Angle>(m_player.bob * 0x0300)), FromInt(2));
    }
    Camera camera{m_player.position.x, m_player.position.y, m_player.z + bob,
                  m_player.angle, m_player.sector};
    m_renderer->BeginFrame(camera);
    m_renderer->Clear();
    m_renderer->RenderWorld();

    for (const Actor& actor : m_actors) {
        if (!actor.active) continue;
        const char frame = FrameForState(actor);
        std::int32_t rotation = 0;
        if (actor.kind == ActorKind::Enemy && actor.state != AiState::Dying &&
            actor.state != AiState::Dead) {
            rotation = m_renderer->SpriteRotation(actor.position, actor.angle);
        }
        const Patch* patch =
            m_assets->SpriteFrame(actor.sprite, frame, rotation);
        if (patch == nullptr || !patch->Valid()) continue;
        std::int16_t light = 160;
        if (actor.sector >= 0 &&
            static_cast<std::size_t>(actor.sector) < m_wad->SectorCount()) {
            light = m_wad->Sector(static_cast<std::size_t>(actor.sector)).light;
        }
        m_renderer->DrawSprite(actor.position, actor.z, actor.angle, *patch,
                               light, actor.shadow);
    }
}

void Game::DrawWeapon() {
    if (m_player.weapon == Weapon::Count || m_player.dead) return;
    char name[9]{};
    const char* prefix = "PISG";
    switch (m_player.weapon) {
    case Weapon::Fist: prefix = "PUNG"; break;
    case Weapon::Pistol: prefix = "PISG"; break;
    case Weapon::Shotgun: prefix = "SHTG"; break;
    case Weapon::Chaingun: prefix = "CHGG"; break;
    case Weapon::RocketLauncher: prefix = "MISG"; break;
    case Weapon::Chainsaw: prefix = "SAWG"; break;
    default: break;
    }
    char frame = 'A';
    const std::int32_t cooldown = m_player.weapon_cooldown;
    std::int32_t elapsed = 0;
    std::int32_t total = 1;
    switch (m_player.weapon) {
    case Weapon::Fist: total = 8; elapsed = total - cooldown;
        if (cooldown > 0) frame = elapsed < 3 ? 'B' : (elapsed < 6 ? 'C' : 'D');
        break;
    case Weapon::Pistol: total = 10; elapsed = total - cooldown;
        if (cooldown > 0) {
            if (elapsed < 3) frame = 'B';
            else if (elapsed < 6) frame = 'C';
            else if (elapsed < 8) frame = 'D';
            else frame = 'E';
        }
        break;
    case Weapon::Shotgun: total = 30; elapsed = total - cooldown;
        if (cooldown > 0) {
            if (elapsed < 10) frame = 'B';
            else if (elapsed < 20) frame = 'C';
            else frame = 'D';
        }
        break;
    case Weapon::Chaingun:
        frame = cooldown > 0 ? 'B' : 'A';
        break;
    case Weapon::RocketLauncher:
        frame = cooldown > 0 ? 'B' : 'A';
        break;
    case Weapon::Chainsaw:
        if (cooldown > 0) {
            const std::int32_t step = (m_player.bob / 3) & 3;
            frame = step < 2 ? 'B' : (step == 2 ? 'C' : 'D');
        }
        break;
    default: break;
    }
    name[0] = prefix[0]; name[1] = prefix[1]; name[2] = prefix[2];
    name[3] = prefix[3]; name[4] = frame; name[5] = '0'; name[6] = '\0';
    const Patch* patch = m_assets->PatchNamed(name);
    if (patch == nullptr || !patch->Valid()) return;
    std::int32_t bob_x = 0;
    std::int32_t bob_y = 0;
    if (m_controls.forward || m_controls.backward ||
        m_controls.strafe_left || m_controls.strafe_right) {
        bob_x = ToInt(Mul(SinQ16(static_cast<Angle>(m_player.bob * 0x0200)),
                          FromInt(3)));
        bob_y = Abs(ToInt(Mul(SinQ16(static_cast<Angle>(m_player.bob * 0x0400)),
                              FromInt(2))));
    }
    const std::int32_t x = (VIEW_WIDTH - patch->width) / 2 + bob_x;
    const std::int32_t y = VIEW_HEIGHT - patch->height + bob_y;
    m_renderer->BlitPatch(*patch, x, y, 0);
}

void Game::DrawStatusBar(aura::gfx::Canvas& canvas) {
    const Patch* bar = m_assets->StatusBar();
    if (bar != nullptr && bar->Valid()) {
        m_renderer->BlitPatch(*bar, 0, VIEW_HEIGHT, 0);
    } else {
        canvas.FillRect(gfx::Rect<std::int32_t>{0, VIEW_HEIGHT, 320, 32},
                        Color::Rgb(0x30343A));
    }

    const auto draw_number = [this](std::int32_t value, std::int32_t x,
                                    std::int32_t y, std::int32_t width,
                                    bool percent) {
        std::int32_t digits[6]{};
        std::int32_t count = 0;
        std::int32_t v = value < 0 ? 0 : value;
        if (v == 0) {
            digits[count++] = 0;
        } else {
            while (v > 0 && count < 6) {
                digits[count++] = v % 10;
                v /= 10;
            }
        }
        std::int32_t cursor = x + width * 14;
        for (std::int32_t i = 0; i < count; ++i) {
            char name[9] = {'S', 'T', 'T', 'N', 'U', 'M',
                            static_cast<char>('0' + digits[i]), '0', '\0'};
            const Patch* digit = m_assets->PatchNamed(name);
            if (digit == nullptr) continue;
            cursor -= digit->width;
            m_renderer->BlitPatch(*digit, cursor, y, 0);
        }
        if (percent) {
            const Patch* sign = m_assets->PatchNamed("STTPRCNT");
            if (sign != nullptr) m_renderer->BlitPatch(*sign, x + width * 14, y, 0);
        }
    };

    draw_number(CurrentAmmo(), 44, 171, 3, false);
    draw_number(m_player.health, 90, 171, 3, true);
    draw_number(m_player.armor, 221, 171, 3, true);

    // Les trois emplacements de cartes de la barre d'etat.
    if ((m_player.keys & 1u) != 0) {
        canvas.FillRect(gfx::Rect<std::int32_t>{239, 171, 8, 5},
                        Color::Rgb(0x4C9AFF));
    }
    if ((m_player.keys & 2u) != 0) {
        canvas.FillRect(gfx::Rect<std::int32_t>{239, 181, 8, 5},
                        Color::Rgb(0xF2B84B));
    }
    if ((m_player.keys & 4u) != 0) {
        canvas.FillRect(gfx::Rect<std::int32_t>{239, 191, 8, 5},
                        Color::Rgb(0xE5645B));
    }
}

void Game::DrawOverlayText(aura::gfx::Canvas& canvas, const char* text,
                           std::int32_t y, std::uint32_t color,
                           std::int32_t scale) {
    const std::int32_t width = Canvas::TextWidth(text, scale);
    const std::int32_t x = (VIEW_WIDTH - width) / 2;
    canvas.DrawText(x + 1, y + 1, text, Color::Rgb(0x000000), scale);
    canvas.DrawText(x, y, text, Color::Rgb(color), scale);
}

void Game::DrawTitle(aura::gfx::Canvas& canvas) {
    if (m_renderer != nullptr) {
        m_renderer->FillRect(0, 0, VIEW_WIDTH, FRAME_HEIGHT, 0x080808u);
        const Patch* title = m_assets->TitlePicture();
        if (title != nullptr && title->Valid()) {
            m_renderer->BlitPatch(*title, 0, 0, 0);
        }
    }
    canvas.FillRectBlend(gfx::Rect<std::int32_t>{0, 90, 320, 110},
                        Color::Rgba(0, 0, 0, 190));

    DrawOverlayText(canvas, "AURAOS PRESENTE", 94, DIM, 1);

    BasicText<64> difficulty;
    difficulty.Append("DIFFICULTE : ");
    difficulty.Append(DifficultyName(m_difficulty));
    const char* labels[4] = {
        "NOUVELLE PARTIE",
        difficulty.CStr(),
        "COMMANDES",
        "QUITTER",
    };
    for (std::int32_t i = 0; i < 4; ++i) {
        const std::uint32_t color = i == m_menu_index ? YELLOW : WHITE;
        const std::int32_t width = Canvas::TextWidth(labels[i], 1);
        const std::int32_t x = (VIEW_WIDTH - width) / 2;
        canvas.DrawText(x + 1, 116 + i * 17 + 1, labels[i], Color::Rgb(0x000000), 1);
        canvas.DrawText(x, 116 + i * 17, labels[i], Color::Rgb(color), 1);
        if (i == m_menu_index) {
            canvas.DrawText(x - 12, 116 + i * 17, ">", Color::Rgb(YELLOW), 1);
        }
    }
    DrawOverlayText(canvas, "FLECHES : CHOISIR   ENTREE : VALIDER", 184, DIM, 1);
}

void Game::DrawHelp(aura::gfx::Canvas& canvas) {
    if (m_renderer != nullptr) {
        m_renderer->FillRect(0, 0, VIEW_WIDTH, FRAME_HEIGHT, 0x0A0C10u);
    }
    DrawOverlayText(canvas, "COMMANDES", 16, YELLOW, 2);
    const char* lines[] = {
        "Z / HAUT      AVANCER",
        "S / BAS       RECULER",
        "Q / GAUCHE    PAS DE COTE GAUCHE",
        "D / DROITE    PAS DE COTE DROIT",
        "FLECHES       TOURNER",
        "MAJ           COURIR",
        "CTRL / SOURIS TIRER",
        "ESPACE        OUVRIR / ACTIONNER",
        "1 - 5         CHOISIR UNE ARME",
        "TAB           CARTE",
        "ECHAP         PAUSE",
    };
    for (std::int32_t i = 0; i < 11; ++i) {
        canvas.DrawText(26, 48 + i * 13, lines[i], Color::Rgb(WHITE), 1);
    }
    DrawOverlayText(canvas, "ECHAP POUR REVENIR", 190, DIM, 1);
}

void Game::DrawPause(aura::gfx::Canvas& canvas) {
    canvas.FillRectBlend(gfx::Rect<std::int32_t>{0, 0, 320, 200},
                        Color::Rgba(0, 0, 0, 150));
    DrawOverlayText(canvas, "PAUSE", 54, YELLOW, 2);
    const char* items[3] = {"REPRENDRE", "RECOMMENCER", "MENU PRINCIPAL"};
    for (std::int32_t i = 0; i < 3; ++i) {
        const std::uint32_t color = i == m_pause_index ? YELLOW : WHITE;
        const std::int32_t width = Canvas::TextWidth(items[i], 1);
        const std::int32_t x = (VIEW_WIDTH - width) / 2;
        canvas.DrawText(x, 100 + i * 20, items[i], Color::Rgb(color), 1);
        if (i == m_pause_index) {
            canvas.DrawText(x - 12, 100 + i * 20, ">", Color::Rgb(YELLOW), 1);
        }
    }
}

void Game::DrawIntermission(aura::gfx::Canvas& canvas) {
    if (m_renderer != nullptr) {
        m_renderer->FillRect(0, 0, VIEW_WIDTH, FRAME_HEIGHT, 0x0A0C10u);
    }
    if (m_screen == Screen::Victory) {
        DrawOverlayText(canvas, "EPISODE TERMINE", 30, RED, 2);
        DrawOverlayText(canvas, "PHOBOS EST LIBERE", 66, YELLOW, 2);
        DrawOverlayText(canvas, "LES DEMONS ONT ETE REPoussES", 100, WHITE, 1);
        DrawOverlayText(canvas, "ENTREE POUR REVENIR AU MENU", 150, DIM, 1);
        return;
    }
    BasicText<32> title;
    title.Append("E1M");
    title.AppendUnsigned(static_cast<std::uint64_t>(m_level));
    title.Append(" TERMINE");
    DrawOverlayText(canvas, title.CStr(), 18, YELLOW, 2);

    const std::int32_t kill_pct = m_total_kills > 0
                                      ? (m_killed * 100) / m_total_kills
                                      : 100;
    const std::int32_t item_pct = m_total_items > 0
                                      ? (m_items * 100) / m_total_items
                                      : 100;
    const std::int32_t secret_pct = m_total_secrets > 0
                                        ? (m_secrets * 100) / m_total_secrets
                                        : 100;
    BasicText<64> line;
    line.Append("MONSTRES : ");
    line.AppendUnsigned(static_cast<std::uint64_t>(kill_pct));
    line.Append(" %   ");
    line.AppendUnsigned(static_cast<std::uint64_t>(m_killed));
    line.Append('/');
    line.AppendUnsigned(static_cast<std::uint64_t>(m_total_kills));
    DrawOverlayText(canvas, line.CStr(), 62, WHITE, 1);

    line.Clear();
    line.Append("OBJETS   : ");
    line.AppendUnsigned(static_cast<std::uint64_t>(item_pct));
    line.Append(" %   ");
    line.AppendUnsigned(static_cast<std::uint64_t>(m_items));
    line.Append('/');
    line.AppendUnsigned(static_cast<std::uint64_t>(m_total_items));
    DrawOverlayText(canvas, line.CStr(), 82, WHITE, 1);

    line.Clear();
    line.Append("SECRETS  : ");
    line.AppendUnsigned(static_cast<std::uint64_t>(secret_pct));
    line.Append(" %   ");
    line.AppendUnsigned(static_cast<std::uint64_t>(m_secrets));
    line.Append('/');
    line.AppendUnsigned(static_cast<std::uint64_t>(m_total_secrets));
    DrawOverlayText(canvas, line.CStr(), 102, WHITE, 1);

    DrawOverlayText(canvas, "ENTREE POUR LE NIVEAU SUIVANT", 150, YELLOW, 1);
    DrawOverlayText(canvas, "ECHAP POUR LE MENU", 170, DIM, 1);
}

void Game::DrawAutomap(aura::gfx::Canvas& canvas) {
    if (m_renderer != nullptr) {
        m_renderer->FillRect(0, 0, VIEW_WIDTH, VIEW_HEIGHT, 0x080808u);
    }
    if (m_wad == nullptr || m_wad->VertexCount() == 0) return;
    Fixed min_x = m_wad->Vertex(0).x;
    Fixed max_x = min_x;
    Fixed min_y = m_wad->Vertex(0).y;
    Fixed max_y = min_y;
    for (std::size_t i = 1; i < m_wad->VertexCount(); ++i) {
        min_x = Min(min_x, m_wad->Vertex(i).x);
        max_x = Max(max_x, m_wad->Vertex(i).x);
        min_y = Min(min_y, m_wad->Vertex(i).y);
        max_y = Max(max_y, m_wad->Vertex(i).y);
    }
    const std::int32_t span_x = Max(1, ToInt(max_x - min_x));
    const std::int32_t span_y = Max(1, ToInt(max_y - min_y));
    const std::int32_t scale_x = (VIEW_WIDTH - 24) / span_x;
    const std::int32_t scale_y = (VIEW_HEIGHT - 16) / span_y;
    const std::int32_t scale = scale_x < scale_y ? scale_x : scale_y;
    const std::int32_t use_scale = scale < 1 ? 1 : scale;

    const auto project = [&](Vec2 point) {
        return gfx::Point<std::int32_t>{
            12 + (ToInt(point.x - min_x) * use_scale),
            8 + (ToInt(point.y - min_y) * use_scale)};
    };
    for (std::size_t i = 0; i < m_wad->LineCount(); ++i) {
        const MapLineDef& line = m_wad->Line(i);
        const auto a = project(Vec2{m_wad->Vertex(line.v1).x,
                                    m_wad->Vertex(line.v1).y});
        const auto b = project(Vec2{m_wad->Vertex(line.v2).x,
                                    m_wad->Vertex(line.v2).y});
        std::uint32_t color = line.back < 0 ? 0x8C3A32u : 0x40516Bu;
        if (line.special != 0) color = YELLOW;
        canvas.DrawLine(a, b, Color::Rgb(color), 1);
    }
    const auto player = project(m_player.position);
    const Vec2 direction{DirX(m_player.angle), DirY(m_player.angle)};
    const auto tip = gfx::Point<std::int32_t>{
        player.x + ToInt(Mul(direction.x, FromInt(24))),
        player.y + ToInt(Mul(direction.y, FromInt(24)))};
    canvas.DrawLine(player, tip, Color::Rgb(RED), 2);
    DrawOverlayText(canvas, "CARTE - TAB POUR REVENIR", 190, DIM, 1);
}

} // namespace doom
