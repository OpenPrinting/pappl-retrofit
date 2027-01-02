//
// PPD/Classic CUPS driver retro-fit Printer Application Library
// (libpappl-retrofit) for the Printer Application Framework (PAPPL)
//
// child-log-private.h
//
// Log relay for forked filter processes
//
// Copyright © 2026 by OpenPrinting.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#ifndef _PAPPL_RETROFIT_CHILD_LOG_PRIVATE_H_
#  define _PAPPL_RETROFIT_CHILD_LOG_PRIVATE_H_

//
// Include necessary headers...
//

#  include <stdbool.h>
#  include <pappl/pappl.h>


//
// C++ magic...
//

#  ifdef __cplusplus
extern "C" {
#  endif // __cplusplus


//
// Types...
//

// Handles a relayed message in the main process; "job_id" is 0 for
// messages that do not belong to a job, and "job" is NULL when there
// is no such job (any more)
typedef void (*pr_child_log_cb_t)(pappl_system_t *system, pappl_job_t *job,
				  int job_id, int level, const char *message);


//
// Functions...
//

extern bool	_prChildLogInChild(void);
extern bool	_prChildLogSend(pappl_job_t *job, int job_id, int level,
				const char *message);
extern bool	_prChildLogStart(pappl_system_t *system, pr_child_log_cb_t cb);


//
// C++ magic...
//

#  ifdef __cplusplus
}
#  endif // __cplusplus

#endif // !_PAPPL_RETROFIT_CHILD_LOG_PRIVATE_H_
