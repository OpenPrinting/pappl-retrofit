//
// =============================================================================
//  test_option_poll.c — Unit tests for reading the printer's answers when
//                       polling option defaults from the device
//                       (pappl-retrofit/pappl-retrofit.c::
//                        _prPollDeviceOptionDefaults)
// =============================================================================
//
//  Target source : pappl-retrofit/pappl-retrofit.c
//  Target header : pappl-retrofit/pappl-retrofit-private.h
//
//  Public surface exercised:
//
//    int _prPollDeviceOptionDefaults(pappl_printer_t *printer,
//                                    bool installable,
//                                    cups_option_t **defaults);
//
//  For each option with a "*?<Option>" query in the PPD file the
//  function sends the PostScript query code to the printer and reads
//  the answer line, skipping blank lines.  The tests add a printer on
//  a "test" device scheme whose read callback plays back the answers
//  given by the test, so no real printer is needed.
//
//  Tests:
//
//    T01 ─ A plain answer is taken as the option's default.
//    T02 ─ Blank lines before the answer are skipped.
//    T03 ─ An answer of only blank lines filling the whole read buffer
//          is skipped, without reading beyond the end of the buffer.
//    T04 ─ A blank line does not make old buffer contents count as the
//          answer.
//    T05 ─ An answer longer than the read buffer is dropped without
//          trying to read into the full buffer.
//

#include "test-internal.h"
#include "pappl-retrofit-private.h"
#include "libcups2-private.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


//
// PPD file used by the tests.  The query code of "XNone" is logged from
// the read buffer before the answer is read, a 1-byte answer leaves
// "None", a valid choice, after the 2nd byte of the buffer...
//

static const char * const test_ppd =
  "*PPD-Adobe: \"4.3\"\n"
  "*FormatVersion: \"4.3\"\n"
  "*FileVersion: \"1.0\"\n"
  "*LanguageVersion: English\n"
  "*LanguageEncoding: ISOLatin1\n"
  "*PCFileName: \"TEST.PPD\"\n"
  "*Manufacturer: \"Test\"\n"
  "*Product: \"(Test Printer)\"\n"
  "*ModelName: \"Test Printer\"\n"
  "*NickName: \"Test Printer\"\n"
  "*PSVersion: \"(3010.000) 0\"\n"
  "*LanguageLevel: \"3\"\n"
  "*ColorDevice: False\n"
  "*DefaultColorSpace: Gray\n"
  "*OpenUI *PageSize/Media Size: PickOne\n"
  "*OrderDependency: 10 AnySetup *PageSize\n"
  "*DefaultPageSize: Letter\n"
  "*PageSize Letter/US Letter: \"<</PageSize[612 792]>>setpagedevice\"\n"
  "*PageSize A4/A4: \"<</PageSize[595 842]>>setpagedevice\"\n"
  "*?PageSize: \"(Letter) = flush\"\n"
  "*CloseUI: *PageSize\n"
  "*OpenUI *PageRegion/Media Size: PickOne\n"
  "*OrderDependency: 10 AnySetup *PageRegion\n"
  "*DefaultPageRegion: Letter\n"
  "*PageRegion Letter/US Letter: \"<</PageSize[612 792]>>setpagedevice\"\n"
  "*PageRegion A4/A4: \"<</PageSize[595 842]>>setpagedevice\"\n"
  "*CloseUI: *PageRegion\n"
  "*DefaultImageableArea: Letter\n"
  "*ImageableArea Letter/US Letter: \"18 36 594 756\"\n"
  "*ImageableArea A4/A4: \"18 36 577 806\"\n"
  "*DefaultPaperDimension: Letter\n"
  "*PaperDimension Letter/US Letter: \"612 792\"\n"
  "*PaperDimension A4/A4: \"595 842\"\n"
  "*OpenUI *XNone/Test Option: PickOne\n"
  "*OrderDependency: 20 AnySetup *XNone\n"
  "*DefaultXNone: One\n"
  "*XNone One/One: \"\"\n"
  "*XNone None/None: \"\"\n"
  "*?XNone: \"%%None\"\n"
  "*CloseUI: *XNone\n";


//
// Answers played back by the test device...
//

static const char * const *answers = NULL;
static int                answer_num = 0;
static int                empty_reads = 0;	// Reads with no room


static bool
#ifdef HAVE_PAPPL1
test_open(pappl_device_t *device, const char *device_uri, const char *name)
#else
test_open(pappl_device_t *device, const char *device_uri, pappl_job_t *name)
#endif // HAVE_PAPPL1
{
  (void)device;
  (void)device_uri;
  (void)name;

  return (true);
}


static void
test_close(pappl_device_t *device)
{
  (void)device;
}


static ssize_t
test_read(pappl_device_t *device, void *buffer, size_t bytes)
{
  const char *answer;			// Next answer
  size_t     len;			// Length of answer


  (void)device;

  if (bytes == 0)
    empty_reads ++;

  // When the test's answers are used up the printer does not know the
  // option, this ends the query of each further option
  if (answers && answers[answer_num])
    answer = answers[answer_num ++];
  else
    answer = "Unknown\n";

  if ((len = strlen(answer)) > bytes)
    len = bytes;
  memcpy(buffer, answer, len);

  return ((ssize_t)len);
}


static ssize_t
test_write(pappl_device_t *device, const void *buffer, size_t bytes)
{
  (void)device;
  (void)buffer;

  return ((ssize_t)bytes);
}


static pappl_preason_t
test_status(pappl_device_t *device)
{
  (void)device;

  return (PAPPL_PREASON_NONE);
}


//
// 'poll_defaults()' - Poll the option defaults with the given answers.
//

static const char *			// O - Default polled for the option
poll_defaults(pappl_printer_t    *printer,	// I - Printer
              const char         *option,	// I - Option to look up
              const char * const *replies)	// I - Answers of the printer
{
  static char   value[256];		// Value found
  cups_option_t *defaults = NULL;	// Polled defaults
  int           num_defaults;		// Number of polled defaults
  const char    *val;			// Value of the option


  answers     = replies;
  answer_num  = 0;
  empty_reads = 0;

  num_defaults = _prPollDeviceOptionDefaults(printer, false, &defaults);
  if ((val = cupsGetOption(option, num_defaults, defaults)) != NULL)
    snprintf(value, sizeof(value), "%s", val);
  else
    snprintf(value, sizeof(value), "(none)");
  cupsFreeOptions(num_defaults, defaults);

  return (value);
}


int
main(void)
{
  static pr_printer_app_config_t      config;
  static pr_printer_app_global_data_t global_data;
  static pr_ppd_path_t                ppd_path;
  static pappl_pr_driver_t            drivers[] =
  {
    { "test", "Test Printer", NULL, NULL }
  };
  char            ppdfile[256],		// PPD file
                  spooldir[256],	// Spool directory
                  blank[1024],		// Buffer-filling blank answer
                  longline[1100];	// Answer longer than the buffer
  int             fd;			// File descriptor
  FILE            *fp;			// PPD file
  cups_array_t    *stream_formats;	// Stream formats
  pappl_printer_t *printer;		// Printer
  const char      *val;			// Polled value


  snprintf(ppdfile, sizeof(ppdfile), "/tmp/test-option-poll-XXXXXX");
  snprintf(spooldir, sizeof(spooldir), "/tmp/test-option-poll-spool-XXXXXX");
  if ((fd = mkstemp(ppdfile)) < 0 || !mkdtemp(spooldir))
  {
    perror("mkstemp");
    return (1);
  }
  if ((fp = fdopen(fd, "w")) == NULL)
  {
    perror(ppdfile);
    return (1);
  }
  fputs(test_ppd, fp);
  fclose(fp);

  stream_formats = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);
  cupsArrayAdd(stream_formats, (void *)&PR_STREAM_CUPS_RASTER);
  cupsArrayAdd(stream_formats, (void *)&PR_STREAM_POSTSCRIPT);
  cupsArrayAdd(stream_formats, (void *)&PR_STREAM_PDF);

  config.stream_formats = stream_formats;
  global_data.config    = &config;
  global_data.system    = papplSystemCreate(PAPPL_SOPTIONS_NONE,
					    "test_option_poll", 0, NULL,
					    spooldir, "/dev/null",
					    PAPPL_LOGLEVEL_FATAL, NULL, false);
  snprintf(global_data.filter_dir, sizeof(global_data.filter_dir),
	   "/nonexistent");
  pthread_mutex_init(&global_data.temp_ppd_mutex, NULL);
  global_data.temp_ppd_files = cupsArrayNew(NULL, NULL, NULL, 0, NULL, NULL);

  ppd_path.driver_name = "test";
  ppd_path.ppd_path    = ppdfile;
  global_data.ppd_paths =
    cupsArrayNew((cups_array_cb_t)_prComparePPDPaths, NULL, NULL, 0, NULL,
		 NULL);
  cupsArrayAdd(global_data.ppd_paths, &ppd_path);

  papplDeviceAddScheme("test", PAPPL_DEVTYPE_CUSTOM_LOCAL, NULL, test_open,
		       test_close, test_read, test_write, test_status, NULL);
  papplSystemSetPrinterDrivers(global_data.system, 1, drivers, NULL, NULL,
			       _prDriverSetup, &global_data);

  testBegin("Create printer on test device");
  printer = papplPrinterCreate(global_data.system, 0, "test", "test",
			       "MFG:Test;MDL:Test Printer;", "test://printer");
  testEnd(printer != NULL);
  if (!printer)
    return (1);

  testBegin("T01: a plain answer is the default");
  val = poll_defaults(printer, "PageSize",
	     (const char * const []){ "A4\n", NULL });
  testEndMessage(!strcmp(val, "A4"), "PageSize=%s", val);

  testBegin("T02: blank lines before the answer are skipped");
  val = poll_defaults(printer, "PageSize",
	     (const char * const []){ "\r\n", " \n", "A4\r\n", NULL });
  testEndMessage(!strcmp(val, "A4"), "PageSize=%s", val);

  testBegin("T03: a blank answer filling the buffer is skipped");
  memset(blank, '\n', sizeof(blank) - 1);
  blank[sizeof(blank) - 1] = '\0';
  val = poll_defaults(printer, "PageSize",
	     (const char * const []){ blank, "A4\n", NULL });
  testEndMessage(!strcmp(val, "A4"), "PageSize=%s", val);

  testBegin("T04: a blank line does not make old data the answer");
  val = poll_defaults(printer, "XNone",
	     (const char * const []){ "Letter\n", "\n", "One\n", NULL });
  testEndMessage(!strcmp(val, "One"), "XNone=%s", val);

  testBegin("T05: an answer longer than the buffer is dropped");
  memset(longline, 'x', sizeof(longline) - 1);
  longline[sizeof(longline) - 1] = '\0';
  val = poll_defaults(printer, "PageSize",
		      (const char * const []){ longline, "A4\n", NULL });
  testEndMessage(!strcmp(val, "(none)") && empty_reads == 0,
		 "PageSize=%s, %d reads into the full buffer", val,
		 empty_reads);

  papplPrinterDelete(printer);
  papplSystemDelete(global_data.system);
  cupsArrayDelete(global_data.ppd_paths);
  cupsArrayDelete(global_data.temp_ppd_files);
  cupsArrayDelete(stream_formats);
  unlink(ppdfile);
  rmdir(spooldir);

  return (testsPassed ? 0 : 1);
}
