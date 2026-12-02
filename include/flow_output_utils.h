#ifndef FLOW_OUTPUT_UTILS_H
#define FLOW_OUTPUT_UTILS_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

struct _FILETIME;

#define FLOW_CLR_GREEN "\x1b[32m"
#define FLOW_CLR_GRAY "\x1b[90m"
#define FLOW_CLR_DIM "\x1b[2m"
#define FLOW_CLR_RED "\x1b[31m"
#define FLOW_CLR_YELLOW "\x1b[33m"
#define FLOW_CLR_BLUE "\x1b[34m"
#define FLOW_CLR_BRIGHT_BLUE "\x1b[94m"
#define FLOW_CLR_MAGENTA "\x1b[35m"
#define FLOW_CLR_CYAN "\x1b[36m"
#define FLOW_CLR_BRIGHT_RED "\x1b[91m"
#define FLOW_CLR_BRIGHT_YELLOW "\x1b[93m"
#define FLOW_CLR_BRIGHT_WHITE "\x1b[97m"
#define FLOW_CLR_RESET "\x1b[0m"

#define FLOW_ANSI_STRIP_EXPAND_CUF 0x0001u

#define FLOW_TABLE_COL_SEP '|'
#define FLOW_TABLE_RULE_CROSS '+'
#define FLOW_TABLE_RULE_DASH '-'

typedef struct
{
    int         enabled;
    double      interval_ms;
    double      next_emit_ms;
    unsigned    total_items;
    unsigned    processed_items;
    const char* flow_name;
    const char* item_label;
    const char* metric_label;
} flow_batch_progress_t;

void        flow_set_color_enabled(int enabled);
int         flow_is_color_enabled(void);
void        flow_set_result_path_enabled(int enabled);
int         flow_is_result_path_enabled(void);
int         flow_auto_detect_color_enabled(void);
int flow_parse_u32_value(const char* text, uint32_t* out_value, int allow_zero);
int         flow_parse_cycles_value(const char* text, uint32_t* out_cycles);
int         flow_progress_value_looks_numeric(const char* text);
int         flow_parse_progress_seconds(const char* text, double* out_seconds);
int         flow_try_handle_progress_option(int argc, char** argv, int* argi,
                                            const char* scope_name,
                                            int*        progress_enabled,
                                            double*     progress_interval_seconds);
int         flow_try_handle_runtime_option(int argc, char** argv, int* argi,
                                           const char* scope_name);
int         flow_try_handle_common_flow_option(int argc, char** argv, int* argi,
                                               const char* scope_name,
                                               int*        color_enabled,
                                               uint32_t*   max_cycles);
double      flow_debug_scan_now_ms(void);
void        flow_debug_scan_begin(const char* flow_name, const char* path,
                                  const char* mode);
void        flow_debug_scan_step(const char* stage, const char* mode,
                                 double elapsed_ms);
void        flow_debug_scan_done(const char* flow_name, const char* path,
                                 const char* mode, double total_ms);
void        flow_enable_ansi_colors(void);
void        flow_force_ansi_reset_now(void);
void        flow_print_version(FILE* out);
void        flow_print_usage_banner(FILE* out);
void        flow_print_common_usage_options(FILE* out);
const char* flow_color_code(const char* code);
size_t      flow_strip_ansi_bytes(const uint8_t* src, size_t len, char* out,
                                  size_t out_size, unsigned flags);
void        flow_convert_text_for_console(const char* input, char* out,
                                          size_t out_size);
void        flow_print_converted_text(const char* text);
size_t      flow_text_display_width(const char* text);
const char* flow_table_border_color(void);
const char* flow_table_name_color(void);
const char* flow_table_semantic_color(const char* text);
void        flow_table_print_border_pipe(void);
void        flow_table_print_border_rule(const char* rule);
void        flow_append_delimited_token(char** cursor, size_t* remaining,
                                        const char* separator, const char* token,
                                        int add_separator);
void        flow_format_display_path(const char* input_path, char* out,
                                     size_t out_size);
void        flow_print_compact_line(const char* input_path, const char* color,
                                    const char* text);
void        flow_print_named_result_line(
           const char* input_path, int recognized, const char* recognized_name,
           const char* recognized_color, const char* unrecognized_text,
           int output_written, const char* effective_output_path,
           const char* trailing_color, const char* trailing_label,
           const char* trailing_text);
void flow_print_detail_line(const char* label, const char* text);
int  flow_write_host_output_file(const char* output_path, const void* data,
                                 size_t data_len, char* out_err,
                                 size_t out_err_size);
void flow_print_table_cell_left(const char* text, int width);
void flow_print_table_cell_left_colored(const char* text, int width,
                                        const char* color);
void flow_print_table_cell_right_u(unsigned value, int width);
void flow_print_table_cell_right_ull(unsigned long long value, int width);
void flow_format_filetime_local(const struct _FILETIME* filetime, char* out,
                                size_t out_size);
void flow_print_library_info_header(const char* library_name, uint16_t version,
                                    uint16_t revision);
void flow_format_progress_bar(unsigned percent, char* out, size_t out_size);
void flow_batch_progress_print_counting(const char* flow_name,
                                        const char* item_label);
int  flow_batch_progress_prepare_for_wildcard(
     flow_batch_progress_t* progress, const char* flow_name,
     const char* item_label, const char* metric_label, const char* pattern,
     int recursive, double interval_seconds, unsigned metric_total);
void flow_batch_progress_begin(flow_batch_progress_t* progress,
                               const char* flow_name, const char* item_label,
                               const char* metric_label, unsigned total_items,
                               double interval_seconds, unsigned metric_total);
void flow_batch_progress_advance(flow_batch_progress_t* progress,
                                 unsigned               metric_total);
void flow_batch_progress_finish(flow_batch_progress_t* progress,
                                unsigned               metric_total);

#endif
