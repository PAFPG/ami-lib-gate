#ifndef FLOW_PARALLEL_UTILS_H
#define FLOW_PARALLEL_UTILS_H

#include <stddef.h>
#include <stdint.h>
#include "host_platform.h"

typedef struct
{
    char** items;
    size_t count;
    size_t capacity;
} flow_path_list_t;

typedef struct
{
    HANDLE process_handle;
    DWORD  process_id;
    char   input_path[MAX_PATH * 2];
    char   output_path[MAX_PATH * 2];
} flow_worker_process_t;

typedef void (*flow_manifest_path_cb_t)(const char* path, void* user_ctx);

int      flow_parse_jobs_value(const char* text, unsigned* out_jobs);
unsigned flow_get_logical_processor_count(void);
unsigned flow_choose_auto_jobs(size_t item_count);
void     flow_path_list_free(flow_path_list_t* list);
int      flow_collect_input_path_cb(const char* full_path, void* user_ctx);
int      flow_get_current_executable_path(char* out, size_t out_size);
int      flow_get_temp_root(char* out, size_t out_size);
int      flow_build_worker_command_line(
         char* out, size_t out_size, const char* exe_path, int argc, char** argv,
         int input_arg_index, const char* skip_option_name,
         const char* manifest_option_name, const char* start_option_name,
         const char* count_option_name, const char* manifest_path,
         uint32_t worker_start, uint32_t worker_count, int force_color);
int  flow_make_temp_file_path(const char* prefix, char* out, size_t out_size);
int  flow_make_temp_output_path(char* out, size_t out_size);
int  flow_write_path_manifest(const flow_path_list_t* path_list, char* out_path,
                              size_t out_path_size);
int  flow_for_each_manifest_path(const char* manifest_path,
                                 uint32_t worker_start, uint32_t worker_count,
                                 flow_manifest_path_cb_t callback,
                                 void* user_ctx, int* out_matched);
int  flow_start_worker_process(flow_worker_process_t* worker,
                               const char* input_path, const char* command_line);
void flow_replay_worker_output(const char* output_path);
void flow_cleanup_worker_process(flow_worker_process_t* worker);

#endif