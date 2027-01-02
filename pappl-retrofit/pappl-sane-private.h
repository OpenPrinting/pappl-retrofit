//
// PPD/Classic CUPS driver retro-fit Printer Application Library
// (libpappl-retrofit) for the Printer Application Framework (PAPPL)
//
// pappl-sane-private.h
//
// SANE scanning helpers, for use once PAPPL gets a scanner API.
//
// Copyright © 2024 by Akarshan Kapoor.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#ifndef _PAPPL_RETROFIT_PAPPL_SANE_PRIVATE_H_
#  define _PAPPL_RETROFIT_PAPPL_SANE_PRIVATE_H_

//
// Include necessary headers...
//

#  include <sane/sane.h>


//
// C++ magic...
//

#  ifdef __cplusplus
extern "C" {
#  endif // __cplusplus


//
// Functions...
//

extern SANE_Status	_prSaneInit(void);
extern void		_prSaneExit(void);
extern SANE_Status	_prSaneGetDevices(const SANE_Device ***device_list);
extern SANE_Status	_prSaneOpen(const char *device_name,
				    SANE_Handle *handle);
extern void		_prSaneCancel(SANE_Handle handle);
extern void		_prSaneClose(SANE_Handle handle);
extern SANE_Status	_prSaneScanToFile(SANE_Handle handle,
					  const char *filename);


//
// C++ magic...
//

#  ifdef __cplusplus
}
#  endif // __cplusplus

#endif // !_PAPPL_RETROFIT_PAPPL_SANE_PRIVATE_H_
