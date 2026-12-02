#include <stdint.h>

int      g_trace_enabled = 0;
int      g_verbose_enabled = 0;
int      g_debug_scan_enabled = 0;
int      g_ignore_missing_lvo = 0;
int      g_no_max_cycles = 0;
uint32_t g_max_cycles_override = 0;
char     g_output_dir_host[1024] = "";
char     g_amiga_root_host[1024] = "";
