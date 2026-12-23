#ifndef PC_APP_SERIAL_PORT_H
#define PC_APP_SERIAL_PORT_H

#include <windows.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define SERIAL_MAX_PORTS        32
#define SERIAL_PORT_NAME_LEN    32

typedef struct {
    HANDLE   handle;
    char     port_name[SERIAL_PORT_NAME_LEN];
    uint32_t baudrate;
    bool     is_open;
} serial_port_t;

/* Liệt kê các cổng COM đang có trên Windows qua Registry SERIALCOMM */
int serial_list_ports(char ports[][SERIAL_PORT_NAME_LEN], int max_ports);

bool serial_open(serial_port_t *sp, const char *port_name, uint32_t baudrate);
void serial_close(serial_port_t *sp);

/* Trả về >= 0 số byte đọc được, hoặc -1 nếu mất kết nối / lỗi phần cứng */
int serial_read(serial_port_t *sp, char *buf, size_t max_len);

/* Trả về số byte ghi được, hoặc -1 nếu mất kết nối / lỗi ghi */
int serial_write(serial_port_t *sp, const char *data, size_t len);

/* Kiểm tra tình trạng đường truyền COM */
bool serial_is_alive(serial_port_t *sp);

#endif /* PC_APP_SERIAL_PORT_H */
