#pragma once

/**
 * @file game.hpp
 * @brief Etat, simulation et interface du jeu Doom.
 *
 * Le jeu est une reimplementation native en C++ du moteur de Doom : carte WAD,
 * joueur, monstres, armes, objets, portes et fin de niveau. Toute la
 * simulation utilise la virgule fixe ; le rendu est confie a `Renderer`.
 */

#include <cstddef>
#include <cstdint>

#include "doom/assets.hpp"
#include "doom/fixed.hpp"
#include "doom/renderer.hpp"
#include "doom/wad.hpp"

namespace aura::gfx {
    class Canvas;
}

namespace doom {

    inline constexpr std::size_t MAX_ACTORS = 512;
    inline constexpr std::size_t MAX_LEVEL_LINES = MAX_MAP_LINES;
    inline constexpr std::int32_t TIC_MS = 28;
    inline constexpr std::int32_t TIC_US = 28'571;

    enum class Difficulty : std::uint8_t {
        TooYoung,
        NotTooRough,
        HurtMePlenty,
        UltraViolence,
        Nightmare,
    };

    enum class Screen : std::uint8_t {
        Title,
        Help,
        Playing,
        Paused,
        Dead,
        Intermission,
        Victory,
    };

    enum class Weapon : std::uint8_t {
        Fist,
        Pistol,
        Shotgun,
        Chaingun,
        RocketLauncher,
        Chainsaw,
        Count,
    };

    enum class ActorKind : std::uint8_t {
        Enemy,
        Item,
        Decoration,
        Projectile,
        Effect,
    };

    enum class AiState : std::uint8_t {
        Idle,
        Chase,
        Attack,
        Pain,
        Dying,
        Dead,
    };

    enum class Behavior : std::uint8_t {
        None,
        Zombie,
        ShotgunGuy,
        Imp,
        Demon,
        Baron,
        Barrel,
        ImpFireball,
        BaronFireball,
        PlayerRocket,
        Effect,
    };

    enum class ItemEffect : std::uint8_t {
        None,
        Shotgun,
        Chaingun,
        RocketLauncher,
        Chainsaw,
        Bullets,
        Shells,
        Rockets,
        Cells,
        HealthBonus,
        Stimpack,
        Medikit,
        ArmorBonus,
        GreenArmor,
        BlueArmor,
        Soulsphere,
        Megasphere,
        BlueKey,
        YellowKey,
        RedKey,
        Backpack,
        Berserk,
        RadiationSuit,
        ComputerMap,
        Invulnerability,
    };

    struct Controls {
        bool forward = false;
        bool backward = false;
        bool strafe_left = false;
        bool strafe_right = false;
        bool turn_left = false;
        bool turn_right = false;
        bool run = false;
        bool fire = false;
        bool use = false;
    };

    struct Player {
        Vec2 position{};
        Fixed z = 0;
        Angle angle = 0;
        std::int16_t sector = -1;
        std::int32_t health = 100;
        std::int32_t armor = 0;
        std::int32_t armor_class = 0;
        std::int32_t ammo[4]{}; ///< balles, obus, roquettes, cellules
        bool weapons[static_cast<std::size_t>(Weapon::Count)]{};
        Weapon weapon = Weapon::Pistol;
        Weapon pending_weapon = Weapon::Pistol;
        std::int32_t weapon_cooldown = 0;
        std::int32_t weapon_frame = 0;
        std::int32_t bob = 0;
        std::int32_t view_height = 41;
        bool dead = false;
        std::uint8_t keys = 0;
        bool backpack = false;
        std::int32_t berserk = 0;
        std::int32_t invulnerability = 0;
        std::int32_t radiation = 0;
        std::int32_t computer_map = 0;
    };

    struct Actor {
        bool active = false;
        ActorKind kind = ActorKind::Decoration;
        Behavior behavior = Behavior::None;
        ItemEffect item = ItemEffect::None;
        std::uint16_t type = 0;
        Vec2 position{};
        Vec2 velocity{};
        Fixed z = 0;
        Angle angle = 0;
        Fixed radius = 0;
        Fixed height = 0;
        std::int32_t health = 0;
        std::int32_t speed = 0;
        std::int32_t damage = 0;
        std::int32_t pain_chance = 0;
        std::int32_t state_timer = 0;
        std::int32_t frame_timer = 0;
        AiState state = AiState::Idle;
        bool shadow = false;
        bool count_kill = false;
        bool count_item = false;
        bool solid = false;
        bool shootable = false;
        char sprite[5]{};
        std::int16_t sector = -1;
        std::int32_t lifetime = 0;
        std::int32_t owner = -1;
    };

    class Game {
    public:
        Game() = default;

        [[nodiscard]] bool Initialise(WadFile& wad, AssetStore& assets, Renderer& renderer);
        void StartNewGame(Difficulty difficulty);
        void Tick(std::uint64_t uptime_ms);
        void Draw(aura::gfx::Canvas& output);

        void SetControls(const Controls& controls) { m_controls = controls; }
        void PressUse() { m_use_requested = true; }
        void PressEnter();
        void PressEscape();
        void MenuUp();
        void MenuDown();
        void SelectWeapon(Weapon weapon);
        void NextWeapon();
        void ToggleAutomap() { m_automap = !m_automap; }

        [[nodiscard]] Screen CurrentScreen() const { return m_screen; }
        [[nodiscard]] const Player& PlayerState() const { return m_player; }
        [[nodiscard]] std::int32_t LevelNumber() const { return m_level; }
        [[nodiscard]] bool QuitRequested() const { return m_quit_requested; }
        [[nodiscard]] Difficulty CurrentDifficulty() const { return m_difficulty; }
        void CycleDifficulty(std::int32_t direction);

    private:
        void ResetTitle();
        void LoadLevel(std::int32_t level);
        void ResetLevelState();
        void SpawnThing(const MapThing& thing, bool first_player_start);
        void SpawnActor(const Actor& actor);
        void TickOnce();
        void MovePlayer();
        void UpdateSectors();
        void UpdateActors();
        void UpdatePlayerWeapon();
        void UpdateWalkTriggers();
        void CheckPickups();
        void CheckSecrets();
        void FireWeapon();
        void FireHitscan(std::int32_t damage, std::int32_t pellets,
                         Angle spread);
        void SpawnProjectile(Vec2 origin, Angle angle, Behavior behavior,
                             std::int32_t speed, std::int32_t damage);
        void DamageActor(std::int32_t index, std::int32_t damage);
        void DamagePlayer(std::int32_t damage);
        void ExplodeBarrel(std::int32_t index);
        void ApplyItem(const Actor& actor);
        void UseLine();
        void OpenDoor(std::uint16_t tag, bool stay_open, std::uint8_t key);
        void OpenDoorSector(std::int16_t sector, bool stay_open);
        void ActivateLift(std::uint16_t tag);
        void FinishLevel();
        void NextLevel();
        void Die();
        void RestartLevel();

        void DrawWorld();
        void DrawWeapon();
        void DrawStatusBar(aura::gfx::Canvas& canvas);
        void DrawTitle(aura::gfx::Canvas& canvas);
        void DrawHelp(aura::gfx::Canvas& canvas);
        void DrawPause(aura::gfx::Canvas& canvas);
        void DrawIntermission(aura::gfx::Canvas& canvas);
        void DrawAutomap(aura::gfx::Canvas& canvas);
        void DrawOverlayText(aura::gfx::Canvas& canvas, const char* text,
                             std::int32_t y, std::uint32_t color,
                             std::int32_t scale = 1);
        void SetMessage(const char* text);
        void AddEffect(const char* sprite, Vec2 position, Fixed z,
                       std::int32_t lifetime, std::int32_t frames);
        [[nodiscard]] bool LineOfSight(Vec2 from, Vec2 to) const;
        [[nodiscard]] bool BlockedSegment(Vec2 from, Vec2 to) const;
        [[nodiscard]] bool SectorCanStand(std::int16_t sector) const;
        [[nodiscard]] bool ActorBlocked(const Actor& actor, Vec2 from,
                                         Vec2 to) const;
        [[nodiscard]] std::int32_t SectorFloor(std::int16_t sector) const;
        [[nodiscard]] std::int32_t SectorCeiling(std::int16_t sector) const;
        [[nodiscard]] const char* WeaponName(Weapon weapon) const;
        [[nodiscard]] std::int32_t CurrentAmmo() const;
        [[nodiscard]] bool HasAmmo(Weapon weapon) const;
        [[nodiscard]] std::int32_t Random(std::int32_t low, std::int32_t high);
        [[nodiscard]] std::uint32_t NextRandom();
        [[nodiscard]] std::int32_t FindFreeActor() const;
        [[nodiscard]] std::int32_t FindNearestUseLine() const;
        [[nodiscard]] bool WalkoverSpecial(std::uint16_t special) const;
        [[nodiscard]] bool UseSpecial(std::uint16_t special) const;

        WadFile* m_wad = nullptr;
        AssetStore* m_assets = nullptr;
        Renderer* m_renderer = nullptr;
        bool m_ready = false;

        Screen m_screen = Screen::Title;
        Difficulty m_difficulty = Difficulty::HurtMePlenty;
        Player m_player{};
        Actor m_actors[MAX_ACTORS]{};
        std::int8_t m_walk_side[MAX_LEVEL_LINES]{};
        bool m_secret_seen[MAX_MAP_SECTORS]{};
        Controls m_controls{};
        bool m_use_requested = false;
        bool m_quit_requested = false;
        bool m_automap = false;

        std::int32_t m_level = 1;
        std::int32_t m_menu_index = 0;
        std::int32_t m_pause_index = 0;
        std::int32_t m_last_tick_ms = 0;
        std::int32_t m_tick_accumulator = 0;
        std::int32_t m_damage_flash = 0;
        std::int32_t m_bonus_flash = 0;
        std::int32_t m_message_timer = 0;
        char m_message[96]{};

        std::int32_t m_killed = 0;
        std::int32_t m_total_kills = 0;
        std::int32_t m_items = 0;
        std::int32_t m_total_items = 0;
        std::int32_t m_secrets = 0;
        std::int32_t m_total_secrets = 0;
        std::uint32_t m_random = 0x1D2E3F4Au;
    };

} // namespace doom
