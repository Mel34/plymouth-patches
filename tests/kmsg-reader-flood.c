/* kmsg-reader-flood.c - reproduces plymouthd's abort in ply_kmsg_reader_stop
 *
 * When the kernel overwrites /dev/kmsg records a reader has not read yet,
 * poll reports POLLERR and read returns EPIPE. Plymouth's event loop takes
 * that as a hang-up and frees the reader's fd watch. Unpatched, a later
 * ply_kmsg_reader_stop () stops the freed watch: plymouthd asserts (or this
 * program crashes). With 0002-kmsg-reader-survive-read-errors.patch the
 * reader drops the dead watch, reopens /dev/kmsg, keeps reading and stops
 * cleanly.
 *
 * Needs root, and userspace writes to /dev/kmsg not rate-limited:
 *
 *   echo on > /proc/sys/kernel/printk_devkmsg     # restore: ratelimit
 *
 * Build against a configured Plymouth tree (SRC) and its build dir (BUILD):
 *
 *   gcc -o kmsg-reader-flood kmsg-reader-flood.c \
 *       -I$SRC/src/libply -I$SRC/src/libply-splash-core -I$SRC/src -I$BUILD \
 *       -L$BUILD/src/libply -L$BUILD/src/libply-splash-core \
 *       -lply -lply-splash-core \
 *       -Wl,-rpath,$BUILD/src/libply:$BUILD/src/libply-splash-core
 *
 * Do not use ply_event_loop_run () here: it frees every source when it
 * exits, so any later stop would fail with or without the patch.
 */
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ply-event-loop.h"
#include "ply-kmsg-reader.h"
#include "ply-list.h"
#include "ply-utils.h"

#define FLOOD_LINES 40000

static void
on_tick (void             *data,
         ply_event_loop_t *loop)
{
}

/* Runs the loop one iteration at a time until `seconds` pass or `done`. */
static int
spin (ply_event_loop_t  *loop,
      double             seconds,
      ply_kmsg_reader_t *reader,
      bool               until_dropped,
      bool               until_reopened)
{
        double until = ply_get_timestamp () + seconds;
        int iterations = 0;

        while (ply_get_timestamp () < until) {
                if (until_dropped && reader->fd_watch == NULL)
                        break;
                if (until_reopened && reader->fd_watch != NULL)
                        break;
                ply_event_loop_watch_for_timeout (loop, 0.01, on_tick, NULL);
                ply_event_loop_process_pending_events (loop);
                iterations++;
        }

        return iterations;
}

int
main (void)
{
        ply_event_loop_t *loop = ply_event_loop_get_default ();
        ply_kmsg_reader_t *reader = ply_kmsg_reader_new ();
        const char *probe = "<3>kmsg-reader-flood: still reading\n";
        char line[200];
        int fd, i;

        ply_kmsg_reader_start (reader);
        if (reader->kmsg_fd < 0) {
                fprintf (stderr, "cannot open /dev/kmsg (run as root)\n");
                return 2;
        }

        /* Wrap the ring buffer past the reader before it reads anything. */
        fd = open ("/dev/kmsg", O_WRONLY);
        memset (line, 'x', sizeof(line) - 1);
        line[sizeof(line) - 2] = '\n';
        line[sizeof(line) - 1] = '\0';
        for (i = 0; i < FLOOD_LINES; i++) {
                if (write (fd, line, strlen (line)) < 0)
                        break;
        }
        close (fd);

        spin (loop, 2.0, reader, true, false);
        /* Unpatched, the reader never notices: its fd_watch stays set, now
         * pointing at freed memory, and the stop below crashes. */
        printf ("reader noticed the lost records: %s\n", reader->fd_watch == NULL ? "yes" :
                "no (unpatched Plymouth never does; patched, check printk_devkmsg)");

        spin (loop, 1.0, reader, false, true);

        fd = open ("/dev/kmsg", O_WRONLY);
        if (write (fd, probe, strlen (probe)) < 0)
                perror ("write");
        close (fd);
        spin (loop, 0.3, reader, false, false);
        printf ("messages received after reopening: %d\n", ply_list_get_length (reader->kmsg_messages));

        ply_kmsg_reader_stop (reader);
        printf ("stopped cleanly\n");
        ply_kmsg_reader_free (reader);
        return 0;
}
