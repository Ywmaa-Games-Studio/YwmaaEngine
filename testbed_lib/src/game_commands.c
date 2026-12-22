#include <core/console.h>
#include <application_types.h>
#include <core/event.h>
#include <renderer/renderer_frontend.h>

void game_command_exit(CONSOLE_COMMAND_CONTEXT context) {
    PRINT_DEBUG("game exit called!");
    event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0});
}

void game_command_perf(CONSOLE_COMMAND_CONTEXT context) {
    (void)context;
    renderer_frame_stats_log();
}

void game_setup_commands(APPLICATION* game_instance) {
    console_command_register("exit", 0, game_command_exit);
    console_command_register("quit", 0, game_command_exit);
    console_command_register("perf", 0, game_command_perf);
}

void game_remove_commands(APPLICATION* game_instance) {
    console_command_unregister("exit");
    console_command_unregister("quit");
    console_command_unregister("perf");
}
