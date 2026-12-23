#ifndef PC_APP_LOGGER_H
#define PC_APP_LOGGER_H

#include "protocol.h"
#include <stdbool.h>

bool logger_init(const char *csv_path, const char *event_path);
void logger_close(void);

void logger_write_sample(const sensor_sample_t *s);
void logger_write_event(const char *level, const char *fmt, ...);

void logger_format_timestamp(char *out, size_t out_size);

#endif /* PC_APP_LOGGER_H */
