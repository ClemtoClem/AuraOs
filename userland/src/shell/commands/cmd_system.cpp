#include "shell/register_command.hpp"

// Mettre en pause la tâche courrante, ou tâche particulière, ou mettre en pause le système pendant un temps donné
// task.sleep(ms, optional<id|name>) -> bool
// system.sleep(ms)

// Renoyer les informations du systeme
// system.info() ->string

// Renvoyer en ms ou en s depuis combient de temps le system a démarré
// system.uptime.millisecond() -> integer
// system.uptime.second() -> integer

// Redémarrer le systeme à partir d'un certin delais
// system.reboot(optional<delay>)

// Eteindre le systeme proprement à partir d'un certin delais
// system.poxeroff(optional<delay>)