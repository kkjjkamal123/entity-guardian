/* Serial link to the STM32 safety controller (115200 8N1, framed lines, see common/frame.h). */
#include <fcntl.h>
#include <pthread.h>
#include <termios.h>
#include <unistd.h>
#include "frame.h"
#include "guardian.h"

static int fd = -1;

static void *reader(void *arg)
{
    (void)arg;
    char line[64], c;
    size_t len = 0;
    while (read(fd, &c, 1) == 1) {
        if (c == '\r')
            continue;
        if (c != '\n') {
            if (len < sizeof line - 1)
                line[len++] = c;
            else
                len = 0; /* overlong garbage: drop */
            continue;
        }
        line[len] = 0;
        len = 0;
        if (frame_check(line) == 0)
            g_stm32_event(line);
    }
    return NULL;
}

int uart_start(const char *dev)
{
    if ((fd = open(dev, O_RDWR | O_NOCTTY)) < 0)
        return -1;
    struct termios t;
    if (tcgetattr(fd, &t) == 0) {
        cfsetispeed(&t, B115200);
        cfsetospeed(&t, B115200);
        t.c_iflag &= ~(IXON | IXOFF | ICRNL | INLCR | IGNCR | ISTRIP);
        t.c_oflag &= ~OPOST;
        t.c_lflag &= ~(ICANON | ECHO | ECHOE | ECHONL | ISIG | IEXTEN);
        t.c_cflag &= ~(CSIZE | PARENB | CSTOPB);
        t.c_cflag |= CS8 | CLOCAL | CREAD;
        t.c_cc[VMIN] = 1;
        t.c_cc[VTIME] = 0;
        tcsetattr(fd, TCSANOW, &t);
    }
    tcflush(fd, TCIFLUSH); /* drop what the driver buffered while nobody was reading: stale samples */
    pthread_t th;
    return pthread_create(&th, NULL, reader, NULL) == 0 ? 0 : -1;
}

void uart_send(const char *payload)
{
    char b[64];
    int n = frame_seal(b, sizeof b, payload);
    if (fd >= 0 && n > 0 && write(fd, b, (size_t)n) < 0) {
        /* link down: the STM32 notices the missing heartbeat on its own */
    }
}
