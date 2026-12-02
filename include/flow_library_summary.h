#ifndef FLOW_LIBRARY_SUMMARY_H
#define FLOW_LIBRARY_SUMMARY_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct
{
    const char* label;
    unsigned    value;
} flow_metric_item_t;

void flow_print_library_identity_line(FILE* out, const char* label,
                                      uint32_t base, uint16_t ver,
                                      uint16_t rev);
void flow_print_missing_libraries(FILE* out, const char* flow_name);
void flow_print_library_metric_line(FILE* out, unsigned indent_spaces,
                                    const char*               primary_label,
                                    unsigned                  primary_value,
                                    const flow_metric_item_t* extras,
                                    size_t                    extras_count);

double flow_summary_now_ms(void);
void   flow_print_scan_summary_line(FILE* out, unsigned indent_spaces,
                                    const flow_metric_item_t* items,
                                    size_t item_count, double elapsed_ms);

#endif
