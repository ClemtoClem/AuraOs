/**
 * @file test_systemd.cpp
 * @brief Tests du gestionnaire d'unites : dependances, etats, redemarrage.
 *
 * Les tests utilisent une action de demarrage injectee : aucun processus reel
 * n'est cree avant le boot, et l'ordre des dependances est observe directement.
 */

#include "lib/text.hpp"
#include "supervisor/manager.hpp"
#include "sys/abi.hpp"

#include "test/framework.hpp"

namespace {

    namespace supervisor = aura::supervisor;
    struct StartLog {
        char order[16]{};
        std::size_t count = 0;
        char fail_first = '\0';

        void Record(const supervisor::Unit& unit) {
            if (count < sizeof(order) - 1) order[count++] = unit.name[0];
        }
    };

    bool RecordStart(supervisor::Unit& unit, void* context) {
        auto* log = static_cast<StartLog*>(context);
        if (log == nullptr) return true;
        if (log->fail_first != '\0' && unit.name[0] == log->fail_first) {
            return false;
        }
        log->Record(unit);
        return true;
    }

} /* namespace */

REGISTER_TEST(supervisor, requires_ordre, aura::kernel::test::Phase::Userland, 300) {
    supervisor::Manager& manager = supervisor::Instance();
    manager.ClearForTest();
    StartLog log;
    aura::kernel::lib::Text error;

    KTEST_ASSERT(manager.AddTestUnit(aura::kernel::lib::StringView{"a.service"},
                                     aura::kernel::lib::StringView{}, aura::kernel::lib::StringView{},
                                     aura::kernel::lib::StringView{}, &RecordStart, &log));
    KTEST_ASSERT(manager.AddTestUnit(aura::kernel::lib::StringView{"b.service"},
                                     aura::kernel::lib::StringView{"a.service"},
                                     aura::kernel::lib::StringView{}, aura::kernel::lib::StringView{},
                                     &RecordStart, &log));
    KTEST_ASSERT(manager.Start(aura::kernel::lib::StringView{"b.service"}, error));
    KTEST_EXPECT_EQ(log.count, 2u);
    KTEST_EXPECT_EQ(log.order[0], 'a');
    KTEST_EXPECT_EQ(log.order[1], 'b');
    KTEST_EXPECT(manager.Find(aura::kernel::lib::StringView{"a.service"})->state ==
                 supervisor::UnitState::Active);
    KTEST_EXPECT(manager.Find(aura::kernel::lib::StringView{"b.service"})->state ==
                 supervisor::UnitState::Active);
    KTEST_EXPECT_GE(manager.JournalCount(), 2u);
    manager.ClearForTest();
}

REGISTER_TEST(supervisor, requires_echec, aura::kernel::test::Phase::Userland, 310) {
    supervisor::Manager& manager = supervisor::Instance();
    manager.ClearForTest();
    StartLog log;
    log.fail_first = 'a';
    aura::kernel::lib::Text error;

    KTEST_ASSERT(manager.AddTestUnit(aura::kernel::lib::StringView{"a.service"},
                                     aura::kernel::lib::StringView{}, aura::kernel::lib::StringView{},
                                     aura::kernel::lib::StringView{}, &RecordStart, &log));
    KTEST_ASSERT(manager.AddTestUnit(aura::kernel::lib::StringView{"b.service"},
                                     aura::kernel::lib::StringView{"a.service"},
                                     aura::kernel::lib::StringView{}, aura::kernel::lib::StringView{},
                                     &RecordStart, &log));
    KTEST_EXPECT_FALSE(manager.Start(aura::kernel::lib::StringView{"b.service"}, error));
    KTEST_EXPECT(manager.Find(aura::kernel::lib::StringView{"a.service"})->state ==
                 supervisor::UnitState::Failed);
    KTEST_EXPECT(manager.Find(aura::kernel::lib::StringView{"b.service"})->state ==
                 supervisor::UnitState::Failed);
    KTEST_EXPECT_GT(manager.JournalCount(), 0u);
    manager.ClearForTest();
}

REGISTER_TEST(supervisor, wants_non_bloquant, aura::kernel::test::Phase::Userland, 320) {
    supervisor::Manager& manager = supervisor::Instance();
    manager.ClearForTest();
    StartLog log;
    log.fail_first = 'w';
    aura::kernel::lib::Text error;

    KTEST_ASSERT(manager.AddTestUnit(aura::kernel::lib::StringView{"w.service"},
                                     aura::kernel::lib::StringView{}, aura::kernel::lib::StringView{},
                                     aura::kernel::lib::StringView{}, &RecordStart, &log));
    KTEST_ASSERT(manager.AddTestUnit(aura::kernel::lib::StringView{"p.service"},
                                     aura::kernel::lib::StringView{}, aura::kernel::lib::StringView{"w.service"},
                                     aura::kernel::lib::StringView{}, &RecordStart, &log));
    KTEST_EXPECT(manager.Start(aura::kernel::lib::StringView{"p.service"}, error));
    KTEST_EXPECT(manager.Find(aura::kernel::lib::StringView{"p.service"})->state ==
                 supervisor::UnitState::Active);
    KTEST_EXPECT(manager.Find(aura::kernel::lib::StringView{"w.service"})->state ==
                 supervisor::UnitState::Failed);
    manager.ClearForTest();
}

REGISTER_TEST(supervisor, wants_desactive_ignore, aura::kernel::test::Phase::Userland, 330) {
    supervisor::Manager& manager = supervisor::Instance();
    manager.ClearForTest();
    StartLog log;
    aura::kernel::lib::Text error;

    KTEST_ASSERT(manager.AddTestUnit(aura::kernel::lib::StringView{"w.service"},
                                     aura::kernel::lib::StringView{}, aura::kernel::lib::StringView{},
                                     aura::kernel::lib::StringView{}, &RecordStart, &log));
    KTEST_ASSERT(manager.AddTestUnit(aura::kernel::lib::StringView{"p.service"},
                                     aura::kernel::lib::StringView{}, aura::kernel::lib::StringView{"w.service"},
                                     aura::kernel::lib::StringView{}, &RecordStart, &log));
    manager.Find(aura::kernel::lib::StringView{"w.service"})->enabled = false;
    KTEST_EXPECT(manager.Start(aura::kernel::lib::StringView{"p.service"}, error));
    KTEST_EXPECT(manager.Find(aura::kernel::lib::StringView{"w.service"})->state ==
                 supervisor::UnitState::Inactive);
    KTEST_EXPECT_EQ(log.count, 1u);
    manager.ClearForTest();
}

REGISTER_TEST(supervisor, arret_et_redemarrage, aura::kernel::test::Phase::Userland, 340) {
    supervisor::Manager& manager = supervisor::Instance();
    manager.ClearForTest();
    StartLog log;
    aura::kernel::lib::Text error;

    KTEST_ASSERT(manager.AddTestUnit(aura::kernel::lib::StringView{"s.service"},
                                     aura::kernel::lib::StringView{}, aura::kernel::lib::StringView{},
                                     aura::kernel::lib::StringView{}, &RecordStart, &log));
    KTEST_ASSERT(manager.Start(aura::kernel::lib::StringView{"s.service"}, error));
    KTEST_EXPECT(manager.Find(aura::kernel::lib::StringView{"s.service"})->state ==
                 supervisor::UnitState::Active);
    KTEST_ASSERT(manager.Stop(aura::kernel::lib::StringView{"s.service"}, error));
    KTEST_EXPECT(manager.Find(aura::kernel::lib::StringView{"s.service"})->state ==
                 supervisor::UnitState::Inactive);
    KTEST_ASSERT(manager.Restart(aura::kernel::lib::StringView{"s.service"}, error));
    KTEST_EXPECT(manager.Find(aura::kernel::lib::StringView{"s.service"})->state ==
                 supervisor::UnitState::Active);
    KTEST_EXPECT_EQ(log.count, 2u);
    KTEST_EXPECT_FALSE(manager.Start(aura::kernel::lib::StringView{"absente.service"}, error));
    manager.ClearForTest();
}

REGISTER_TEST(supervisor, politique_redemarrage, aura::kernel::test::Phase::Userland, 350) {
    supervisor::Manager& manager = supervisor::Instance();
    manager.ClearForTest();
    StartLog log;
    aura::kernel::lib::Text error;

    KTEST_ASSERT(manager.AddTestUnit(aura::kernel::lib::StringView{"loop.service"},
                                     aura::kernel::lib::StringView{}, aura::kernel::lib::StringView{},
                                     aura::kernel::lib::StringView{}, &RecordStart, &log));
    supervisor::Unit* unit = manager.Find(aura::kernel::lib::StringView{"loop.service"});
    KTEST_ASSERT(unit != nullptr);
    unit->restart = supervisor::RestartPolicy::Always;
    KTEST_ASSERT(manager.Start(aura::kernel::lib::StringView{"loop.service"}, error));
    KTEST_EXPECT(unit->state == supervisor::UnitState::Active);

    // Le processus n'existe plus : Poll programme un redemarrage.
    manager.Poll();
    KTEST_EXPECT(unit->state == supervisor::UnitState::Activating);
    KTEST_EXPECT(unit->restart_pending);
    KTEST_EXPECT_EQ(unit->restarts, 1u);

    const auto slept = aura::kernel::sys::Sleep(700);
    KTEST_EXPECT(slept.IsOk());
    manager.Poll();
    KTEST_EXPECT(unit->state == supervisor::UnitState::Active);
    KTEST_EXPECT_EQ(unit->restarts, 1u);

    // Une unite sans politique ne redemarre jamais.
    unit->restart = supervisor::RestartPolicy::Never;
    manager.Poll();
    KTEST_EXPECT(unit->state == supervisor::UnitState::Failed);
    KTEST_EXPECT_FALSE(unit->restart_pending);
    manager.ClearForTest();
}

REGISTER_TEST(supervisor, formats_json_et_script, aura::kernel::test::Phase::Userland, 360) {
    supervisor::Manager& manager = supervisor::Instance();
    manager.ClearForTest();
    aura::kernel::lib::Text error;

    const char json_text[] =
        "{\n"
        "  \"name\": \"json.service\",\n"
        "  \"description\": \"unite JSON\",\n"
        "  \"exec\": \"display\",\n"
        "  \"type\": \"service\",\n"
        "  \"requires\": \"a.service\",\n"
        "  \"restart\": \"on-failure\",\n"
        "  \"enabled\": false\n"
        "}\n";
    KTEST_ASSERT(manager.AddUnitTextForTest(aura::kernel::lib::StringView{json_text}, false, error));
    const supervisor::Unit* json = manager.Find(aura::kernel::lib::StringView{"json.service"});
    KTEST_ASSERT(json != nullptr);
    KTEST_EXPECT(json->restart == supervisor::RestartPolicy::OnFailure);
    KTEST_EXPECT_FALSE(json->enabled);
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{json->require_list},
                    aura::kernel::lib::StringView{"a.service"});

    const char script_text[] =
        "# syntaxe script\n"
        "application script.app {\n"
        "  description Application de test\n"
        "  exec script\n"
        "  wants input.service\n"
        "  restart always\n"
        "  enabled true\n"
        "}\n";
    KTEST_ASSERT(manager.AddUnitTextForTest(aura::kernel::lib::StringView{script_text}, true, error));
    const supervisor::Unit* script = manager.Find(aura::kernel::lib::StringView{"script.app"});
    KTEST_ASSERT(script != nullptr);
    KTEST_EXPECT(script->type == supervisor::UnitType::Application);
    KTEST_EXPECT(script->restart == supervisor::RestartPolicy::Always);
    KTEST_EXPECT(script->enabled);
    KTEST_EXPECT_EQ(aura::kernel::lib::StringView{script->wants},
                    aura::kernel::lib::StringView{"input.service"});
    manager.ClearForTest();
}
