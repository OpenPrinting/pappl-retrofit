//
// PPD/Classic CUPS driver retro-fit Printer Application Library
// (libpappl-retrofit) for the Printer Application Framework (PAPPL)
//
// pappl-sane.c
//
// SANE scanning helpers: list and open SANE devices and write one scan
// to a PNM file.  Nothing calls these yet; they are meant for the
// scanner support once PAPPL has a scanner API.
//
// Copyright © 2024 by Akarshan Kapoor.
//
// Licensed under Apache License v2.0.  See the file "LICENSE" for more
// information.
//

//
// Include necessary headers...
//

#include <pappl-retrofit/pappl-sane-private.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


//
// Constants...
//

#define PR_SANE_READ_SIZE	(32 * 1024)


//
// Types...
//

typedef struct pr_sane_buffer_s		// Growable image buffer
{
  unsigned char	*data;			// Bytes
  size_t	len,			// Bytes used
		alloc;			// Bytes allocated
} pr_sane_buffer_t;


//
// Local functions...
//

static int	pr_sane_append(pr_sane_buffer_t *buf, const unsigned char *data,
			       size_t len);
static int	pr_sane_little_endian(void);
static SANE_Status pr_sane_scan(SANE_Handle handle, FILE *fp);
static void	pr_sane_swap16(unsigned char *data, size_t len);
static int	pr_sane_write_header(FILE *fp, SANE_Frame format, int width,
				     int height, int depth);
static int	pr_sane_write_samples(FILE *fp, unsigned char *data,
				      size_t len, int depth);


//
// '_prSaneInit()' - Initialize the SANE library.
//

SANE_Status
_prSaneInit(void)
{
  SANE_Int version = 0;

  return (sane_init(&version, NULL));
}


//
// '_prSaneExit()' - Shut down the SANE library.
//

void
_prSaneExit(void)
{
  sane_exit();
}


//
// '_prSaneGetDevices()' - Get the NULL-terminated list of SANE devices.
//

SANE_Status
_prSaneGetDevices(const SANE_Device ***device_list)
{
  return (sane_get_devices(device_list, SANE_FALSE));
}


//
// '_prSaneOpen()' - Open a SANE device by name.
//

SANE_Status
_prSaneOpen(const char  *device_name,
	    SANE_Handle *handle)
{
  if (!device_name || !handle)
    return (SANE_STATUS_INVAL);

  return (sane_open(device_name, handle));
}


//
// '_prSaneCancel()' - Cancel the current scan.
//

void
_prSaneCancel(SANE_Handle handle)
{
  sane_cancel(handle);
}


//
// '_prSaneClose()' - Close a SANE device.
//

void
_prSaneClose(SANE_Handle handle)
{
  sane_close(handle);
}


//
// '_prSaneScanToFile()' - Scan one image and write it as PNM to "filename".
//
// The image is written to "filename.part" first and renamed when the
// scan has completed, so "filename" never holds a partial image.
//

SANE_Status
_prSaneScanToFile(SANE_Handle handle,
		  const char  *filename)
{
  SANE_Status	status;			// Scan status
  FILE		*fp;			// Output file
  char		tempname[1024];		// Partial output file


  if (!handle || !filename || !*filename)
    return (SANE_STATUS_INVAL);

  if (snprintf(tempname, sizeof(tempname), "%s.part", filename) >=
      (int)sizeof(tempname))
    return (SANE_STATUS_INVAL);

  if ((fp = fopen(tempname, "wb")) == NULL)
    return (SANE_STATUS_ACCESS_DENIED);

  status = pr_sane_scan(handle, fp);

  // Finish (or abort) the scan in the backend, as scanimage does
  sane_cancel(handle);

  if (fclose(fp) != 0 && status == SANE_STATUS_GOOD)
    status = SANE_STATUS_IO_ERROR;

  if (status == SANE_STATUS_GOOD && rename(tempname, filename) != 0)
    status = SANE_STATUS_ACCESS_DENIED;

  if (status != SANE_STATUS_GOOD)
    unlink(tempname);

  return (status);
}


//
// 'pr_sane_append()' - Append bytes to a growable buffer.
//

static int				// O - 1 on success, 0 on error
pr_sane_append(pr_sane_buffer_t    *buf,	// I - Buffer
	       const unsigned char *data,	// I - Bytes to add
	       size_t              len)		// I - Number of bytes
{
  if (len > SIZE_MAX - buf->len)
    return (0);

  if (buf->len + len > buf->alloc)
  {
    size_t	alloc = buf->alloc ? buf->alloc : 65536;
    unsigned char *temp;

    while (alloc < buf->len + len)
    {
      if (alloc > SIZE_MAX / 2)
        return (0);
      alloc *= 2;
    }

    if ((temp = realloc(buf->data, alloc)) == NULL)
      return (0);

    buf->data  = temp;
    buf->alloc = alloc;
  }

  memcpy(buf->data + buf->len, data, len);
  buf->len += len;

  return (1);
}


//
// 'pr_sane_little_endian()' - Return 1 on little-endian hosts.
//

static int
pr_sane_little_endian(void)
{
  uint16_t	test = 1;

  return (*(unsigned char *)&test == 1);
}


//
// 'pr_sane_scan()' - Scan all frames of one image and write PNM to "fp".
//
// SANE sends 16-bit samples in host byte order; PNM wants big-endian.
//

static SANE_Status
pr_sane_scan(SANE_Handle handle,	// I - Open SANE device
	     FILE        *fp)		// I - Output file
{
  SANE_Status		status;		// SANE status
  SANE_Parameters	params,		// Parameters of the current frame
			first;		// Parameters of the first frame
  unsigned char		*rbuf;		// Read buffer
  pr_sane_buffer_t	image = { NULL, 0, 0 };
					// Buffered image
  int			frame,		// Frame number
			three_pass = 0,	// Separate red/green/blue frames?
			buffering = 0,	// Unknown height, buffer everything?
			swap,		// Swap 16-bit samples?
			have_pending = 0; // Odd byte left from last read?
  unsigned char		pending = 0;	// That byte
  size_t		frame_size = 0,	// Bytes per three-pass frame
			pos,		// Position in the three-pass frame
			height;		// Buffered image height


  memset(&first, 0, sizeof(first));

  if ((rbuf = malloc(PR_SANE_READ_SIZE)) == NULL)
    return (SANE_STATUS_NO_MEM);

  for (frame = 0; ; frame ++)
  {
    if ((status = sane_start(handle)) != SANE_STATUS_GOOD)
      goto done;

    if ((status = sane_get_parameters(handle, &params)) != SANE_STATUS_GOOD)
      goto done;

    if (params.pixels_per_line <= 0 || params.bytes_per_line <= 0)
    {
      status = SANE_STATUS_UNSUPPORTED;
      goto done;
    }

    if (frame == 0)
    {
      first = params;

      switch (params.format)
      {
        case SANE_FRAME_RED :
	case SANE_FRAME_GREEN :
	case SANE_FRAME_BLUE :
	    // Three-pass color: interleave the frames into one RGB image
	    if (params.depth != 8 || params.lines <= 0 ||
		params.bytes_per_line != params.pixels_per_line ||
		(size_t)params.bytes_per_line >
		    SIZE_MAX / 3 / (size_t)params.lines)
	    {
	      status = SANE_STATUS_UNSUPPORTED;
	      goto done;
	    }
	    three_pass = 1;
	    frame_size = (size_t)params.bytes_per_line * (size_t)params.lines;
	    if ((image.data = calloc(3, frame_size)) == NULL)
	    {
	      status = SANE_STATUS_NO_MEM;
	      goto done;
	    }
	    image.len = image.alloc = 3 * frame_size;
	    break;

	case SANE_FRAME_RGB :
	case SANE_FRAME_GRAY :
	    if (params.depth != 8 && params.depth != 16 &&
		(params.depth != 1 || params.format != SANE_FRAME_GRAY))
	    {
	      status = SANE_STATUS_UNSUPPORTED;
	      goto done;
	    }
	    if (params.lines < 0)
	      buffering = 1;	// Hand-held scanners don't know the height
	    else if (!pr_sane_write_header(fp, params.format,
					   params.pixels_per_line,
					   params.lines, params.depth))
	    {
	      status = SANE_STATUS_IO_ERROR;
	      goto done;
	    }
	    break;

	default :
	    status = SANE_STATUS_UNSUPPORTED;
	    goto done;
      }
    }
    else if (params.format < SANE_FRAME_RED ||
	     params.format > SANE_FRAME_BLUE ||
	     params.bytes_per_line != first.bytes_per_line ||
	     params.lines != first.lines)
    {
      status = SANE_STATUS_UNSUPPORTED;
      goto done;
    }

    swap = params.depth == 16 && pr_sane_little_endian();
    pos  = 0;

    for (;;)
    {
      SANE_Int	bytes = 0;		// Bytes read
      size_t	i = 0,			// Index in rbuf
		len;			// Bytes to write

      status = sane_read(handle, rbuf, PR_SANE_READ_SIZE, &bytes);
      if (status == SANE_STATUS_EOF)
        break;
      if (status != SANE_STATUS_GOOD)
        goto done;
      if (bytes <= 0)
        continue;

      if (three_pass)
      {
        size_t	channel = (size_t)(params.format - SANE_FRAME_RED);

        for (; i < (size_t)bytes && pos < frame_size; i ++, pos ++)
	  image.data[3 * pos + channel] = rbuf[i];
      }
      else if (buffering)
      {
        if (!pr_sane_append(&image, rbuf, (size_t)bytes))
	{
	  status = SANE_STATUS_NO_MEM;
	  goto done;
	}
      }
      else
      {
        // Stream to the file; keep 16-bit samples split across reads intact
	if (swap && have_pending)
	{
	  unsigned char sample[2] = { rbuf[0], pending };

	  if (fwrite(sample, 1, 2, fp) != 2)
	  {
	    status = SANE_STATUS_IO_ERROR;
	    goto done;
	  }
	  have_pending = 0;
	  i = 1;
	}

	len = (size_t)bytes - i;
	if (swap && (len & 1))
	{
	  pending      = rbuf[bytes - 1];
	  have_pending = 1;
	  len --;
	}

	if (!pr_sane_write_samples(fp, rbuf + i, len, swap ? 16 : 8))
	{
	  status = SANE_STATUS_IO_ERROR;
	  goto done;
	}
      }
    }

    // Only three-pass scans have more than one frame
    if (!three_pass || params.last_frame || frame >= 2)
      break;
  }

  if (three_pass)
  {
    if (!pr_sane_write_header(fp, SANE_FRAME_RGB, first.pixels_per_line,
			      first.lines, 8) ||
	fwrite(image.data, 1, image.len, fp) != image.len)
    {
      status = SANE_STATUS_IO_ERROR;
      goto done;
    }
  }
  else if (buffering)
  {
    height = image.len / (size_t)first.bytes_per_line;

    if (height == 0 || height > INT32_MAX)
    {
      status = SANE_STATUS_IO_ERROR;
      goto done;
    }

    if (!pr_sane_write_header(fp, first.format, first.pixels_per_line,
			      (int)height, first.depth) ||
	!pr_sane_write_samples(fp, image.data,
			       height * (size_t)first.bytes_per_line,
			       first.depth == 16 && pr_sane_little_endian() ?
			       16 : 8))
    {
      status = SANE_STATUS_IO_ERROR;
      goto done;
    }
  }

  status = fflush(fp) == 0 ? SANE_STATUS_GOOD : SANE_STATUS_IO_ERROR;

 done:

  free(image.data);
  free(rbuf);

  return (status);
}


//
// 'pr_sane_swap16()' - Swap the bytes of 16-bit samples in place.
//

static void
pr_sane_swap16(unsigned char *data,	// I - Samples
	       size_t        len)	// I - Bytes (even)
{
  size_t	i;			// Looping var
  unsigned char	temp;			// Swap byte

  for (i = 0; i + 1 < len; i += 2)
  {
    temp        = data[i];
    data[i]     = data[i + 1];
    data[i + 1] = temp;
  }
}


//
// 'pr_sane_write_header()' - Write a PNM header.
//

static int				// O - 1 on success, 0 on error
pr_sane_write_header(FILE       *fp,	// I - Output file
		     SANE_Frame format,	// I - SANE frame format
		     int        width,	// I - Pixels per line
		     int        height,	// I - Lines
		     int        depth)	// I - Bits per sample
{
  int	ret;				// fprintf() result

  if (format == SANE_FRAME_GRAY && depth == 1)
    ret = fprintf(fp, "P4\n# SANE data follows\n%d %d\n", width, height);
  else
    ret = fprintf(fp, "%s\n# SANE data follows\n%d %d\n%d\n",
		  format == SANE_FRAME_GRAY ? "P5" : "P6", width, height,
		  depth <= 8 ? 255 : 65535);

  return (ret > 0);
}


//
// 'pr_sane_write_samples()' - Write samples, swapping when depth is 16.
//
// Pass 16 only when the samples must be swapped (little-endian host).
//

static int				// O - 1 on success, 0 on error
pr_sane_write_samples(FILE          *fp,	// I - Output file
		      unsigned char *data,	// I - Samples
		      size_t        len,	// I - Bytes
		      int           depth)	// I - 16 to swap bytes
{
  if (len == 0)
    return (1);

  if (depth == 16)
    pr_sane_swap16(data, len);

  return (fwrite(data, 1, len, fp) == len);
}
