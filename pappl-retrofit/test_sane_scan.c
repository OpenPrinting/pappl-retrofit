//
// test_sane_scan.c - scan one image with the SANE helpers
//
// Usage: test_sane_scan DEVICE OUTPUT.pnm [OPTION=VALUE ...]
//
// Options are SANE option names, for example "mode=Color" or
// "resolution=50".
// Exits 77 (skip) when SANE or DEVICE is not available.
//
// Copyright © 2024 by Akarshan Kapoor.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

#include <pappl-retrofit/pappl-sane-private.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


//
// 'set_option()' - Set a SANE option from a NAME=VALUE string.
//

static int				// O - 1 on success, 0 on error
set_option(SANE_Handle handle,		// I - Open device
	   const char  *arg)		// I - NAME=VALUE
{
  const SANE_Option_Descriptor *desc;	// Option descriptor
  const char	*value;			// Value string
  size_t	namelen;		// Length of NAME
  SANE_Int	i,			// Option number
		info,			// Option info
		word;			// Integer/boolean value
  char		string[256];		// String value

  if ((value = strchr(arg, '=')) == NULL)
    return (0);

  namelen = (size_t)(value - arg);
  value ++;

  for (i = 1; (desc = sane_get_option_descriptor(handle, i)) != NULL; i ++)
  {
    if (!desc->name || strlen(desc->name) != namelen ||
	strncmp(desc->name, arg, namelen))
      continue;

    switch (desc->type)
    {
      case SANE_TYPE_BOOL :
	  word = !strcmp(value, "yes") || !strcmp(value, "true") ||
	         !strcmp(value, "1");
	  return (sane_control_option(handle, i, SANE_ACTION_SET_VALUE,
				      &word, &info) == SANE_STATUS_GOOD);

      case SANE_TYPE_INT :
	  word = atoi(value);
	  return (sane_control_option(handle, i, SANE_ACTION_SET_VALUE,
				      &word, &info) == SANE_STATUS_GOOD);

      case SANE_TYPE_FIXED :
	  word = SANE_FIX(atof(value));
	  return (sane_control_option(handle, i, SANE_ACTION_SET_VALUE,
				      &word, &info) == SANE_STATUS_GOOD);

      case SANE_TYPE_STRING :
	  snprintf(string, sizeof(string), "%s", value);
	  return (sane_control_option(handle, i, SANE_ACTION_SET_VALUE,
				      string, &info) == SANE_STATUS_GOOD);

      default :
	  return (0);
    }
  }

  return (0);
}


//
// 'main()' - Scan DEVICE to OUTPUT.
//

int
main(int  argc,
     char *argv[])
{
  SANE_Status	status;			// SANE status
  SANE_Handle	handle;			// Open device
  int		i;			// Looping var

  if (argc < 3)
  {
    fputs("Usage: test_sane_scan DEVICE OUTPUT.pnm [OPTION=VALUE ...]\n",
	  stderr);
    return (1);
  }

  if ((status = _prSaneInit()) != SANE_STATUS_GOOD)
  {
    printf("SKIP sane_init: %s\n", sane_strstatus(status));
    return (77);
  }

  if ((status = _prSaneOpen(argv[1], &handle)) != SANE_STATUS_GOOD)
  {
    printf("SKIP %s: %s\n", argv[1], sane_strstatus(status));
    _prSaneExit();
    return (77);
  }

  for (i = 3; i < argc; i ++)
  {
    if (!set_option(handle, argv[i]))
    {
      printf("FAIL cannot set %s\n", argv[i]);
      _prSaneClose(handle);
      _prSaneExit();
      return (1);
    }
  }

  status = _prSaneScanToFile(handle, argv[2]);

  _prSaneClose(handle);
  _prSaneExit();

  if (status != SANE_STATUS_GOOD)
  {
    printf("FAIL scan: %s\n", sane_strstatus(status));
    return (1);
  }

  printf("PASS %s\n", argv[2]);
  return (0);
}
