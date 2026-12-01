// SPDX-License-Identifier: GPL-3.0-or-later
// The standalone Steam title has no OrbisDesk host process to provide these hooks.
extern "C" {
__attribute__((weak)) int pw_hw_bigpicture_boot(void) { return 0; }
__attribute__((weak)) void pw_hw_close_title(void) {}
__attribute__((weak)) int pw_hw_open_programs(void) { return -1; }
__attribute__((weak)) const char* pw_hw_restart_mode(const char*) { return "error: unavailable"; }
__attribute__((weak)) int pw_hw_steam_exe_running(const char*) { return 0; }
}
