/**
 * @file test_systemd.cpp
 * @brief Tests du gestionnaire d'unites : dependances, etats, redemarrage.
 *
 * Les tests utilisent une action de demarrage injectee : aucun processus reel
 * n'est cree avant le boot, et l'ordre des dependances est observe directement.
 */

#include "core/text.hpp"
#include "systemd/manager.hpp"
#include "sys/abi.hpp"

#include "test/framework.hpp"

namespace {

    namespace systemd = aura::systemd;
    namespace core = aura::core;

    struct StartLog {
        char order[16]{};
        std::size_t count = 0;
        char fail_first = '\0';

        void Record(const systemd::Unit& unit) {
            if (count < sizeof(order) - 1) order[count++] = unit.name[0];
        }
    };

    bool RecordStart(systemd::Unit& unit, void* context) {
        auto* log = static_cast<StartLog*>(context);
        if (log == nullptr) return true;
        if (log->fail_first != '\0' && unit.name[0] == log->fail_first) {
            return false;
        }
        log->Record(unit);
        return true;
    }

} /* namespace */

REGISTER_TEST(systemd, requires_ordre, kernel::test::Phase::Userland, 300) {
    systemd::Manager& manager = systemd::Instance();
    manager.ClearForTest();
    StartLog log;
    core::Text error;

    KTEST_ASSERT(manager.AddTestUnit(core::StringView{"a.service"},
                                     core::StringView{}, core::StringView{},
                                     core::StringView{}, &RecordStart, &log));
    KTEST_ASSERT(manager.AddTestUnit(core::StringView{"b.service"},
                                     core::StringView{"a.service"},
                                     core::StringView{}, core::StringView{},
                                     &RecordStart, &log));
    KTEST_ASSERT(manager.Start(core::StringView{"b.service"}, error));
    KTEST_EXPECT_EQ(log.count, 2u);
    KTEST_EXPECT_EQ(log.order[0], 'a');
    KTEST_EXPECT_EQ(log.order[1], 'b');
    KTEST_EXPECT(manager.Find(core::StringView{"a.service"})->state ==
                 systemd::UnitState::Active);
    KTEST_EXPECT(manager.Find(core::StringView{"b.service"})->state ==
                 systemd::UnitState::Active);
    KTEST_EXPECT_GE(manager.JournalCount(), 2u);
    manager.ClearForTest();
}

REGISTER_TEST(systemd, requires_echec, kernel::test::Phase::Userland, 310) {
    systemd::Manager& manager = systemd::Instance();
    manager.ClearForTest();
    StartLog log;
    log.fail_first = 'a';
    core::Text error;

    KTEST_ASSERT(manager.AddTestUnit(core::StringView{"a.service"},
                                     core::StringView{}, core::StringView{},
                                     core::StringView{}, &RecordStart, &log));
    KTEST_ASSERT(manager.AddTestUnit(core::StringView{"b.service"},
                                     core::StringView{"a.service"},
                                     core::StringView{}, core::StringView{},
                                     &RecordStart, &log));
    KTEST_EXPECT_FALSE(manager.Start(core::StringView{"b.service"}, error));
    KTEST_EXPECT(manager.Find(core::StringView{"a.service"})->state ==
                 systemd::UnitState::Failed);
    KTEST_EXPECT(manager.Find(core::StringView{"b.service"})->state ==
                 systemd::UnitState::Failed);
    KTEST_EXPECT_GT(manager.JournalCount(), 0u);
    manager.ClearForTest();
}

REGISTER_TEST(systemd, wants_non_bloquant, kernel::test::Phase::Userland, 320) {
    systemd::Manager& manager = systemd::Instance();
    manager.ClearForTest();
    StartLog log;
    log.fail_first = 'w';
    core::Text error;

    KTEST_ASSERT(manager.AddTestUnit(core::StringView{"w.service"},
                                     core::StringView{}, core::StringView{},
                                     core::StringView{}, &RecordStart, &log));
    KTEST_ASSERT(manager.AddTestUnit(core::StringView{"p.service"},
                                     core::StringView{}, core::StringView{"w.service"},
                                     core::StringView{}, &RecordStart, &log));
    KTEST_EXPECT(manager.Start(core::StringView{"p.service"}, error));
    KTEST_EXPECT(manager.Find(core::StringView{"p.service"})->state ==
                 systemd::UnitState::Active);
    KTEST_EXPECT(manager.Find(core::StringView{"w.service"})->state ==
                 systemd::UnitState::Failed);
    manager.ClearForTest();
}

REGISTER_TEST(systemd, wants_desactive_ignore, kernel::test::Phase::Userland, 330) {
    systemd::Manager& manager = systemd::Instance();
    manager.ClearForTest();
    StartLog log;
    core::Text error;

    KTEST_ASSERT(manager.AddTestUnit(core::StringView{"w.service"},
                                     core::StringView{}, core::StringView{},
                                     core::StringView{}, &RecordStart, &log));
    KTEST_ASSERT(manager.AddTestUnit(core::StringView{"p.service"},
                                     core::StringView{}, core::StringView{"w.service"},
                                     core::StringView{}, &RecordStart, &log));
    manager.Find(core::StringView{"w.service"})->enabled = false;
    KTEST_EXPECT(manager.Start(core::StringView{"p.service"}, error));
    KTEST_EXPECT(manager.Find(core::StringView{"w.service"})->state ==
                 systemd::UnitState::Inactive);
    KTEST_EXPECT_EQ(log.count, 1u);
    manager.ClearForTest();
}

REGISTER_TEST(systemd, arret_et_redemarrage, kernel::test::Phase::Userland, 340) {
    systemd::Manager& manager = systemd::Instance();
    manager.ClearForTest();
    StartLog log;
    core::Text error;

    KTEST_ASSERT(manager.AddTestUnit(core::StringView{"s.service"},
                                     core::StringView{}, core::StringView{},
                                     core::StringView{}, &RecordStart, &log));
    KTEST_ASSERT(manager.Start(core::StringView{"s.service"}, error));
    KTEST_EXPECT(manager.Find(core::StringView{"s.service"})->state ==
                 systemd::UnitState::Active);
    KTEST_ASSERT(manager.Stop(core::StringView{"s.service"}, error));
    KTEST_EXPECT(manager.Find(core::StringView{"s.service"})->state ==
                 systemd::UnitState::Inactive);
    KTEST_ASSERT(manager.Restart(core::StringView{"s.service"}, error));
    KTEST_EXPECT(manager.Find(core::StringView{"s.service"})->state ==
                 systemd::UnitState::Active);
    KTEST_EXPECT_EQ(log.count, 2u);
    KTEST_EXPECT_FALSE(manager.Start(core::StringView{"absente.service"}, error));
    manager.ClearForTest();
}

REGISTER_TEST(systemd, politique_redemarrage, kernel::test::Phase::Userland, 350) {
    systemd::Manager& manager = systemd::Instance();
    manager.ClearForTest();
    StartLog log;
    core::Text error;

    KTEST_ASSERT(manager.AddTestUnit(core::StringView{"loop.service"},
                                     core::StringView{}, core::StringView{},
                                     core::StringView{}, &RecordStart, &log));
    systemd::Unit* unit = manager.Find(core::StringView{"loop.service"});
    KTEST_ASSERT(unit != nullptr);
    unit->restart = systemd::RestartPolicy::Always;
    KTEST_ASSERT(manager.Start(core::StringView{"loop.service"}, error));
    KTEST_EXPECT(unit->state == systemd::UnitState::Active);

    // Le processus n'existe plus : Poll programme un redemarrage.
    manager.Poll();
    KTEST_EXPECT(unit->state == systemd::UnitState::Activating);
    KTEST_EXPECT(unit->restart_pending);
    KTEST_EXPECT_EQ(unit->restarts, 1u);

    const auto slept = kernel::sys::Sleep(700);
    KTEST_EXPECT(slept.IsOk());
    manager.Poll();
    KTEST_EXPECT(unit->state == systemd::UnitState::Active);
    KTEST_EXPECT_EQ(unit->restarts, 1u);

    // Une unite sans politique ne redemarre jamais.
    unit->restart = systemd::RestartPolicy::Never;
    manager.Poll();
    KTEST_EXPECT(unit->state == systemd::UnitState::Failed);
    KTEST_EXPECT_FALSE(unit->restart_pending);
    manager.ClearForTest();
}

REGISTER_TEST(systemd, formats_json_et_script, kernel::test::Phase::Userland, 360) {
    systemd::Manager& manager = systemd::Instance();
    manager.ClearForTest();
    core::Text error;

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
    KTEST_ASSERT(manager.AddUnitTextForTest(core::StringView{json_text}, false, error));
    const systemd::Unit* json = manager.Find(core::StringView{"json.service"});
    KTEST_ASSERT(json != nullptr);
    KTEST_EXPECT(json->restart == systemd::RestartPolicy::OnFailure);
    KTEST_EXPECT_FALSE(json->enabled);
    KTEST_EXPECT_EQ(core::StringView{json->require_list},
                    core::StringView{"a.service"});

    const char script_text[] =
        "# syntaxe script\n"
        "application script.app {\n"
        "  description Application de test\n"
        "  exec script\n"
        "  wants input.service\n"
        "  restart always\n"
        "  enabled true\n"
        "}\n";
    KTEST_ASSERT(manager.AddUnitTextForTest(core::StringView{script_text}, true, error));
    const systemd::Unit* script = manager.Find(core::StringView{"script.app"});
    KTEST_ASSERT(script != nullptr);
    KTEST_EXPECT(script->type == systemd::UnitType::Application);
    KTEST_EXPECT(script->restart == systemd::RestartPolicy::Always);
    KTEST_EXPECT(script->enabled);
    KTEST_EXPECT_EQ(core::StringView{script->wants},
                    core::StringView{"input.service"});
    manager.ClearForTest();
}
