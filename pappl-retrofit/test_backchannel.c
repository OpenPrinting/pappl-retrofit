#include "test-internal.h"
#include "cups-side-back-channel-private.h"
#include <errno.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>

int
main(void)
{
  char buf[16];
  int pfd[2];
  int closed_fd;
  ssize_t n;

  testBegin("_prBackChannelRead(-1) returns -1 with EBADF");
  errno = 0;
  n = _prBackChannelRead(-1, buf, sizeof(buf), 0.0);
  testEndMessage(n == -1 && errno == EBADF, "n=%zd errno=%d", n, errno);

  testBegin("_prBackChannelWrite(-1) returns -1 with EBADF");
  errno = 0;
  n = _prBackChannelWrite(-1, "x", 1, 0.0);
  testEndMessage(n == -1 && errno == EBADF, "n=%zd errno=%d", n, errno);

  testBegin("_prBackChannelRead(FD_SETSIZE) returns -1 with EBADF");
  errno = 0;
  n = _prBackChannelRead(FD_SETSIZE, buf, sizeof(buf), 0.0);
  testEndMessage(n == -1 && errno == EBADF, "n=%zd errno=%d", n, errno);

  testBegin("_prBackChannelWrite(FD_SETSIZE) returns -1 with EBADF");
  errno = 0;
  n = _prBackChannelWrite(FD_SETSIZE, "x", 1, 0.0);
  testEndMessage(n == -1 && errno == EBADF, "n=%zd errno=%d", n, errno);

  testBegin("_prBackChannelRead on closed fd returns -1 without looping");
  if (pipe(pfd) != 0)
  {
    testEndMessage(false, "pipe failed: %s", strerror(errno));
    return (1);
  }
  closed_fd = pfd[0];
  close(pfd[0]);
  close(pfd[1]);
  errno = 0;
  n = _prBackChannelRead(closed_fd, buf, sizeof(buf), 0.0);
  testEndMessage(n == -1 && errno == EBADF, "n=%zd errno=%d", n, errno);

  testBegin("_prBackChannelWrite and _prBackChannelRead round-trip");
  if (pipe(pfd) != 0)
  {
    testEndMessage(false, "pipe failed: %s", strerror(errno));
    return (1);
  }
  n = _prBackChannelWrite(pfd[1], "ok", 2, 1.0);
  if (n == 2)
    n = _prBackChannelRead(pfd[0], buf, sizeof(buf), 1.0);
  close(pfd[0]);
  close(pfd[1]);
  testEndMessage(n == 2 && memcmp(buf, "ok", 2) == 0, "n=%zd", n);

  return (testsPassed ? 0 : 1);
}
