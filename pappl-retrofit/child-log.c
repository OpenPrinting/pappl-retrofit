//
// PPD/Classic CUPS driver retro-fit Printer Application Library
// (libpappl-retrofit) for the Printer Application Framework (PAPPL)
//
// child-log.c
//
// Log relay for forked filter processes.
//
// cfFilterChain() and cfFilterPOpen() run filter functions in fork()ed
// children of the multi-threaded Printer Application, without exec().
// Such a child must not call PAPPL's logging functions: they take
// mutexes which another thread may have held at the time of the fork(),
// so the child blocks forever (issue #35), and the child also rotates
// the log file behind the parent's back (issue #34).
//
// Children therefore write their log messages into a pipe, and a thread
// in the main process reads them and logs them with PAPPL.
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

//
// Include necessary headers...
//

#include <pappl-retrofit/child-log-private.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>


//
// Types...
//

typedef struct pr_child_log_hdr_s	// Header of a relayed message
{
  pappl_job_t	*job;			// Job or `NULL`, only to compare with
  int32_t	job_id;			// Job ID or 0
  int32_t	level;			// cf_loglevel_t
  uint32_t	length;			// Message length (no nul)
} pr_child_log_hdr_t;

// A record must fit into PIPE_BUF bytes, so that one write() is atomic
// and messages from concurrent children do not get mixed up
#define PR_CHILD_LOG_MAX	(PIPE_BUF - sizeof(pr_child_log_hdr_t))


//
// Local globals...
//

static int		pr_child_log_fds[2] = { -1, -1 };
					// Pipe
static pid_t		pr_child_log_pid = 0;
					// Process ID of the main process
static pappl_system_t	*pr_child_log_system = NULL;
					// System
static pr_child_log_cb_t pr_child_log_cb = NULL;
					// Callback for messages


//
// Local functions...
//

static pappl_job_t	*pr_child_log_find_job(pappl_job_t *job, int job_id);
static void		pr_child_log_job_cb(pappl_printer_t *printer,
					    void *data);
static bool		pr_child_log_read(void *buffer, size_t length);
static void		*pr_child_log_thread(void *data);


//
// '_prChildLogInChild()' - Return whether we are a child process whose
//                          log messages have to go through the relay.
//

bool
_prChildLogInChild(void)
{
  return (pr_child_log_fds[1] >= 0 && getpid() != pr_child_log_pid);
}


//
// '_prChildLogSend()' - Send a log message from a child process to the
//                       main process.  Only uses async-signal-safe calls.
//

bool					// O - `true` on success
_prChildLogSend(pappl_job_t *job,	// I - Job or `NULL`
		int        job_id,	// I - Job ID or 0
		int        level,	// I - cf_loglevel_t
		const char *message)	// I - Message
{
  char			record[PIPE_BUF];	// Header + message
  pr_child_log_hdr_t	hdr;		// Header
  size_t		length;		// Message length
  ssize_t		bytes;		// Bytes written


  if (pr_child_log_fds[1] < 0 || !message)
    return (false);

  if ((length = strlen(message)) > PR_CHILD_LOG_MAX)
    length = PR_CHILD_LOG_MAX;

  hdr.job    = job;
  hdr.job_id = job_id;
  hdr.level  = level;
  hdr.length = (uint32_t)length;

  memcpy(record, &hdr, sizeof(hdr));
  memcpy(record + sizeof(hdr), message, length);

  do
    bytes = write(pr_child_log_fds[1], record, sizeof(hdr) + length);
  while (bytes < 0 && errno == EINTR);

  return (bytes == (ssize_t)(sizeof(hdr) + length));
}


//
// '_prChildLogStart()' - Create the pipe and start the relay thread.
//
// Call once in the main process, after creating the system.
//

bool					// O - `true` on success
_prChildLogStart(pappl_system_t    *system,	// I - System
		 pr_child_log_cb_t cb)		// I - Message callback
{
  pthread_t	tid;			// Relay thread


  if (pr_child_log_fds[1] >= 0)
    return (true);

  if (pipe(pr_child_log_fds))
    return (false);

  // Programs exec()ed by filters (CUPS filters and backends) must not
  // keep the pipe open
  fcntl(pr_child_log_fds[0], F_SETFD, FD_CLOEXEC);
  fcntl(pr_child_log_fds[1], F_SETFD, FD_CLOEXEC);

  pr_child_log_system = system;
  pr_child_log_cb     = cb;
  pr_child_log_pid    = getpid();

  if (pthread_create(&tid, NULL, pr_child_log_thread, NULL))
  {
    close(pr_child_log_fds[0]);
    close(pr_child_log_fds[1]);
    pr_child_log_fds[0] = pr_child_log_fds[1] = -1;
    return (false);
  }

  pthread_detach(tid);

  return (true);
}


//
// 'pr_child_log_find_job()' - Find the job a message belongs to.
//
// PAPPL counts the jobs of each printer separately, so a job of another
// printer can have the same ID.  A child has the job at the same address
// as the main process, but the job can be deleted by now, so make sure
// that a printer still has it.
//

typedef struct pr_child_log_find_s	// Job search
{
  pappl_job_t	*wanted;		// Job in the child
  int		job_id;			// Job ID
  pappl_job_t	*job;			// Job found
} pr_child_log_find_t;

static pappl_job_t *			// O - Job or `NULL`
pr_child_log_find_job(pappl_job_t *job,	// I - Job in the child
		      int         job_id)	// I - Job ID
{
  pr_child_log_find_t	find = { job, job_id, NULL };


  if (job_id > 0)
    papplSystemIteratePrinters(pr_child_log_system, pr_child_log_job_cb,
			       &find);

  return (find.job);
}


//
// 'pr_child_log_job_cb()' - Look for the job on one printer.
//

static void
pr_child_log_job_cb(
    pappl_printer_t *printer,		// I - Printer
    void            *data)		// I - Job search
{
  pr_child_log_find_t *find = (pr_child_log_find_t *)data;


  if (!find->job &&
      papplPrinterFindJob(printer, find->job_id) == find->wanted)
    find->job = find->wanted;
}


//
// 'pr_child_log_read()' - Read exactly "length" bytes from the pipe.
//

static bool				// O - `true` on success
pr_child_log_read(void   *buffer,	// I - Buffer
		  size_t length)	// I - Bytes to read
{
  char		*ptr = (char *)buffer;	// Current position
  ssize_t	bytes;			// Bytes read


  while (length > 0)
  {
    if ((bytes = read(pr_child_log_fds[0], ptr, length)) < 0)
    {
      if (errno == EINTR || errno == EAGAIN)
	continue;
      return (false);
    }
    else if (bytes == 0)
      return (false);

    ptr    += bytes;
    length -= (size_t)bytes;
  }

  return (true);
}


//
// 'pr_child_log_thread()' - Log the messages of the child processes.
//

static void *				// O - Thread exit status
pr_child_log_thread(void *data)		// I - Unused
{
  pr_child_log_hdr_t	hdr;		// Message header
  char			message[PIPE_BUF + 1];
					// Message


  (void)data;

  while (pr_child_log_read(&hdr, sizeof(hdr)))
  {
    if (hdr.length > PR_CHILD_LOG_MAX ||
	!pr_child_log_read(message, hdr.length))
      break;

    message[hdr.length] = '\0';

    (*pr_child_log_cb)(pr_child_log_system,
		       pr_child_log_find_job(hdr.job, hdr.job_id),
		       hdr.job_id, hdr.level, message);
  }

  return (NULL);
}
