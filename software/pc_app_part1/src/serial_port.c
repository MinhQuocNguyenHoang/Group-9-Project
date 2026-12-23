#include "serial_port.h"
#include <stdio.h>
#include <string.h>

int serial_list_ports(char ports[][SERIAL_PORT_NAME_LEN], int max_ports)
{
    HKEY hKey = NULL;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,
                      "HARDWARE\\DEVICEMAP\\SERIALCOMM",
                      0,
                      KEY_READ,
                      &hKey) != ERROR_SUCCESS) {
        return 0;
    }

    int count = 0;
    DWORD idx = 0;
    while (count < max_ports) {
        char val_name[128];
        DWORD val_name_len = sizeof(val_name);
        BYTE data[64];
        DWORD data_len = sizeof(data) - 1U;
        DWORD type = 0;

        LONG rc = RegEnumValueA(hKey, idx, val_name, &val_name_len,
                                NULL, &type, data, &data_len);
        if (rc != ERROR_SUCCESS) {
            break;
        }
        idx++;
        if (type == REG_SZ) {
            data[data_len] = '\0';
            snprintf(ports[count], SERIAL_PORT_NAME_LEN, "%s", (const char *)data);
            count++;
        }
    }

    RegCloseKey(hKey);
    return count;
}

bool serial_open(serial_port_t *sp, const char *port_name, uint32_t baudrate)
{
    if ((sp == NULL) || (port_name == NULL) || (port_name[0] == '\0')) {
        return false;
    }

    serial_close(sp);

    char dev_path[64];
    if (strncmp(port_name, "\\\\.\\", 4) == 0) {
        snprintf(dev_path, sizeof(dev_path), "%s", port_name);
    } else {
        snprintf(dev_path, sizeof(dev_path), "\\\\.\\%s", port_name);
    }

    HANDLE h = CreateFileA(dev_path,
                           GENERIC_READ | GENERIC_WRITE,
                           0,
                           NULL,
                           OPEN_EXISTING,
                           0,
                           NULL);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }

    SetupComm(h, 4096, 4096);

    DCB dcb;
    memset(&dcb, 0, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(h, &dcb)) {
        CloseHandle(h);
        return false;
    }

    dcb.BaudRate        = baudrate;
    dcb.ByteSize        = 8;
    dcb.Parity          = NOPARITY;
    dcb.StopBits        = ONESTOPBIT;
    dcb.fBinary         = TRUE;
    dcb.fParity         = FALSE;
    dcb.fOutxCtsFlow    = FALSE;
    dcb.fOutxDsrFlow    = FALSE;
    dcb.fDtrControl     = DTR_CONTROL_ENABLE;
    dcb.fRtsControl     = RTS_CONTROL_ENABLE;
    dcb.fOutX           = FALSE;
    dcb.fInX            = FALSE;

    if (!SetCommState(h, &dcb)) {
        CloseHandle(h);
        return false;
    }

    /* Timeout đọc ngắn (80ms) để luồng nền phản hồi nhanh khi ngắt kết nối hoặc thoát */
    COMMTIMEOUTS to;
    memset(&to, 0, sizeof(to));
    to.ReadIntervalTimeout         = 20;
    to.ReadTotalTimeoutConstant    = 80;
    to.ReadTotalTimeoutMultiplier  = 0;
    to.WriteTotalTimeoutConstant   = 500;
    to.WriteTotalTimeoutMultiplier = 0;

    if (!SetCommTimeouts(h, &to)) {
        CloseHandle(h);
        return false;
    }

    PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR | PURGE_RXABORT | PURGE_TXABORT);

    sp->handle   = h;
    sp->baudrate = baudrate;
    sp->is_open  = true;
    snprintf(sp->port_name, sizeof(sp->port_name), "%s", port_name);
    return true;
}

void serial_close(serial_port_t *sp)
{
    if (sp == NULL) {
        return;
    }
    if (sp->is_open && (sp->handle != INVALID_HANDLE_VALUE) && (sp->handle != NULL)) {
        CloseHandle(sp->handle);
    }
    sp->handle  = INVALID_HANDLE_VALUE;
    sp->is_open = false;
}

int serial_read(serial_port_t *sp, char *buf, size_t max_len)
{
    if ((sp == NULL) || !sp->is_open || (sp->handle == INVALID_HANDLE_VALUE)) {
        return -1;
    }

    DWORD errors = 0;
    COMSTAT stat;
    if (!ClearCommError(sp->handle, &errors, &stat)) {
        /* Thiết bị USB-UART bị rút ra khỏi máy tính */
        return -1;
    }

    DWORD bytes_read = 0;
    if (!ReadFile(sp->handle, buf, (DWORD)max_len, &bytes_read, NULL)) {
        return -1;
    }
    return (int)bytes_read;
}

int serial_write(serial_port_t *sp, const char *data, size_t len)
{
    if ((sp == NULL) || !sp->is_open || (sp->handle == INVALID_HANDLE_VALUE)) {
        return -1;
    }

    DWORD bytes_written = 0;
    if (!WriteFile(sp->handle, data, (DWORD)len, &bytes_written, NULL)) {
        return -1;
    }
    return (int)bytes_written;
}

bool serial_is_alive(serial_port_t *sp)
{
    if ((sp == NULL) || !sp->is_open || (sp->handle == INVALID_HANDLE_VALUE)) {
        return false;
    }
    DWORD errors = 0;
    COMSTAT stat;
    return ClearCommError(sp->handle, &errors, &stat) ? true : false;
}
