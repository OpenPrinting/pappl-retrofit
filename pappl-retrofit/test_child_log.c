//
// test_child_log.c - Unit test for the log relay of forked filter processes
//                    (pappl-retrofit/child-log.c)
//
// Forks children which log through _prChildLogSend() concurrently and
// checks that the main process receives every message intact.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include "child-log-private.h"
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define NUM_CHILDREN	8
#define NUM_MESSAGES	200

static pthread_mutex_t	lock = PTHREAD_MUTEX_INITIALIZER;
static int		received = 0,	// Messages received
			bad = 0,	// Garbled messages
			long_len = -1;	// Length of the oversized message


//
// 'log_cb()' - Check and count a relayed message.
//

static void
log_cb(pappl_system_t *system,
       pappl_job_t    *job,
       int            job_id,
       int            level,
       const char     *message)
{
  int	child, num;			// Values from the message
  char	tail[32];			// Rest of the message


  (void)system;

  pthread_mutex_lock(&lock);

  if (job_id == 999)
    long_len = (int)strlen(message);
  else if (job || level != 1 ||
	   sscanf(message, "child %d message %d %31s", &child, &num,
		  tail) != 3 ||
	   child != job_id || strcmp(tail, "end"))
    bad ++;
  else
    received ++;

  pthread_mutex_unlock(&lock);
}


//
// 'main()' - Run the test.
//

int
main(void)
{
  int		i, j,			// Looping vars
		status,			// Child exit status
		ret = 0;		// Test result
  pid_t		pid;			// Child process
  char		message[256],		// Message
		*longmsg;		// Message longer than PIPE_BUF
  time_t	end;			// Timeout


  if (_prChildLogInChild())
  {
    puts("FAIL relay inactive but _prChildLogInChild() is true");
    return (1);
  }

  if (!_prChildLogStart(NULL, log_cb))
  {
    puts("FAIL _prChildLogStart()");
    return (1);
  }

  if (_prChildLogInChild())
  {
    puts("FAIL main process thinks it is a child");
    ret = 1;
  }

  for (i = 1; i <= NUM_CHILDREN; i ++)
  {
    if ((pid = fork()) == 0)
    {
      if (!_prChildLogInChild())
	_exit(2);

      for (j = 0; j < NUM_MESSAGES; j ++)
      {
	snprintf(message, sizeof(message), "child %d message %d end", i, j);
	if (!_prChildLogSend(i, 1, message))
	  _exit(3);
      }

      if (i == 1)
      {
        // Oversized messages get truncated, not split
	if ((longmsg = malloc(3 * PIPE_BUF)) == NULL)
	  _exit(5);
	memset(longmsg, 'x', 3 * PIPE_BUF - 1);
	longmsg[3 * PIPE_BUF - 1] = '\0';
	if (!_prChildLogSend(999, 1, longmsg))
	  _exit(4);
	free(longmsg);
      }

      _exit(0);
    }
    else if (pid < 0)
    {
      perror("fork");
      return (1);
    }
  }

  for (i = 0; i < NUM_CHILDREN; i ++)
  {
    if (wait(&status) < 0 || !WIFEXITED(status) || WEXITSTATUS(status))
    {
      printf("FAIL child exited with status %d\n", status);
      ret = 1;
    }
  }

  // Wait for the relay thread to catch up
  for (end = time(NULL) + 10; time(NULL) < end;)
  {
    pthread_mutex_lock(&lock);
    i = received + bad + (long_len >= 0);
    pthread_mutex_unlock(&lock);

    if (i >= NUM_CHILDREN * NUM_MESSAGES + 1)
      break;

    usleep(10000);
  }

  pthread_mutex_lock(&lock);
  printf("%s %d/%d messages relayed, %d garbled\n",
	 received == NUM_CHILDREN * NUM_MESSAGES && !bad ? "PASS" : "FAIL",
	 received, NUM_CHILDREN * NUM_MESSAGES, bad);
  if (received != NUM_CHILDREN * NUM_MESSAGES || bad)
    ret = 1;

  if (long_len <= 0 || long_len >= PIPE_BUF)
  {
    printf("FAIL oversized message: length %d\n", long_len);
    ret = 1;
  }
  else
    printf("PASS oversized message truncated to %d bytes\n", long_len);
  pthread_mutex_unlock(&lock);

  return (ret);
}
