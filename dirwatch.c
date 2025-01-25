/**
 * @file dirwatch.c
 *
 * @brief Watches for directory contents and displays statistics.
 *
 * This program monitors a given directory, clears the screen,
 * and re-displays the directory contents (type, size, octal mode, owner, etc.).
 * It also attempts to show the first line of each file, the target of symlinks,
 * or "(directory)" if the entry is a directory. Characters that are not printable
 * in file lines are replaced with '#'.
 *
 * The display repeats every 3 seconds until Ctrl-C.
 *
 * @warning This code was initally tested on local x86 machine where
 * there was support for ANSI character codes, this program/the Makefile
 * may make use of these, apologies in advance if they are not applied
 * to your terminal, functionality should be the same.
 *
 * @author Ryan Paillet
 * @date January 20th, 2025
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <pwd.h>
#include <time.h>
#include <signal.h>
#include <dirent.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/types.h>

/* Global flag for keeping the application running */
static volatile int keep_running = 1;

/**
 * @brief Interrupt handler
 *
 * Captures SIGINT
 */
void interrupt_handler(int dummy)
{
    (void)dummy;
    keep_running = 0;
}

/**
 * @brief Clears the screen using ANSI escape codes
 *
 * @warning The ANSI code may not work on some systems due to no built in
 * terminal support
 */
void clear_screen()
{
    /* Clear the screen with ANSI code */
    printf("\033[H\033[J");
}

/**
 * @brief Retrieve current terminal size (rows and columns).
 *
 * @warning If ioctl is not supported, then default to 24x80 size terminal
 * screen
 */
void get_terminal_size(int *rows, int *cols)
{
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1)
    {
        *rows = 24;
        *cols = 80;
    }
    else
    {
        *rows = (ws.ws_row > 0) ? ws.ws_row : 24;
        *cols = (ws.ws_col > 0) ? ws.ws_col : 80;
    }
}

/**
 * @brief Getter function to return a string describing the file type
 */
const char *file_type(mode_t mode)
{
    if (S_ISREG(mode))
        return "file";
    if (S_ISDIR(mode))
        return "dir";
    if (S_ISLNK(mode))
        return "link";
    if (S_ISBLK(mode))
        return "blk";
    if (S_ISCHR(mode))
        return "chr";
    if (S_ISFIFO(mode))
        return "fifo";
    if (S_ISSOCK(mode))
        return "sock";
    return "other";
}

/**
 * @brief Retrieves the owner name corresponding to a uid
 *
 * @note Will just return the UID as a string if unable to fetch username
 */
void get_owner_name(uid_t uid, char *owner_buf, size_t buf_len)
{
    struct passwd *pwd = getpwuid(uid);
    if (pwd == NULL)
    {
        snprintf(owner_buf, buf_len, "%u", (unsigned)uid);
    }
    else
    {
        snprintf(owner_buf, buf_len, "%s", pwd->pw_name);
    }
}

/**
 * @brief Reads the first line of a file, replacing unprintable characters with '#'
 * Return 0 on success, -1 on error
 */
int read_first_line(const char *file_path, char *buf, size_t max_len)
{
    int file_descriptor = open(file_path, O_RDONLY);
    if (file_descriptor < 0)
    {
        return -1;
    }

    // Read each character and store it in a buffer, detect if it is an unsigned
    // character that can be printed
    size_t iterationdx = 0;
    char character;
    ssize_t n_read;
    while ((n_read = read(file_descriptor, &character, 1)) == 1 && iterationdx < max_len - 1)
    {
        if (character == '\n')
        {
            break;
        }
        if (isprint((unsigned char)character))
        {
            buf[iterationdx++] = character;
        }
        else
        {
            buf[iterationdx++] = '#';
        }
    }
    buf[iterationdx] = '\0';

    close(file_descriptor);
    return 0;
}

/**
 * @brief Reads the target of a symlink into buffer
 */
int read_link_target(const char *directory_path, char *buf, size_t buf_len)
{
    ssize_t len = readlink(directory_path, buf, buf_len - 1);
    if (len < 0)
    {
        return -1;
    }
    buf[len] = '\0';
    return 0;
}

/**
 * @brief Seperator line
 *
 * Helps with display formatting (not having to rewrite this 100 times)
 */

void display_seperator(int cols)
{

    {
        int i;
        for (i = 0; i < cols; i++)
        {
            putchar('-');
        }
        putchar('\n');
    }
}

/**
 * @brief Prints the directory contents like the one in the project
 * example
 *
 * Will truncate and automatically format the data, but will only update
 * every three seconds
 *
 * @param directory_path path to the directory
 * @param rows number of terminal rows
 * @param cols number of terminal columns
 * @return number of entries displayed
 */

int print_directory_contents(const char *directory_path, int rows, int cols)
{
    DIR *directory = opendir(directory_path);
    if (!directory)
    {
        /* Could not open directory at all. */
        fprintf(stderr, "Unable to open directory '%s': %s\n",
                directory_path, strerror(errno));
        return -1;
    }

    // Read directory entries into a 2D array for a dictionary/hash table
    struct dirent *directory_dictionary;
    int capacity = 128;
    int count = 0;

    char **names = (char **)malloc(capacity * sizeof(char *));
    if (!names)
    {
        fprintf(stderr, "Memory allocation error.\n");
        closedir(directory);
        return -1;
    }

    // Basically the same thing a Fundamentals of Computing hash tables
    while ((directory_dictionary = readdir(directory)) != NULL)
    {
        /// If we run out of space, expand the array (we are making a dictionary hash table!)
        if (count >= capacity)
        {
            capacity *= 2;
            char **tmp = (char **)realloc(names, capacity * sizeof(char *));
            if (!tmp)
            {
                fprintf(stderr, "Memory allocation error.\n");
                // Clean up partial data
                int cleanup_iteration;
                for (cleanup_iteration = 0; cleanup_iteration < count; cleanup_iteration++)
                {
                    free(names[cleanup_iteration]);
                }
                free(names);
                closedir(directory);
                return -1;
            }
            names = tmp;
        }

        // Duplicate the entry name and capture the error that could arise
        names[count] = strdup(directory_dictionary->d_name);
        if (!names[count])
        {
            fprintf(stderr, "Memory allocation error.\n");
            int cleanup_iteration;
            for (cleanup_iteration = 0; cleanup_iteration < count; cleanup_iteration++)
            {
                free(names[cleanup_iteration]);
            }
            free(names);
            closedir(directory);
            return -1;
        }
        count++;
    }
    closedir(directory);

    // Keep track of #files, #dirs, #links, #other files in the directory
    int file_count = 0;
    int dir_count = 0;
    int link_count = 0;
    int other_count = 0;

    /*
     * Headers in the display:
     *   1) heading
     *   2) separator
     *   3) N lines for entries
     *   4) separator
     *   5) summary
     * Display up to (rows - 4) entries before the summary line or truncated
     */
    int max_display_entries = rows - 4;
    if (max_display_entries < 1)
    {
        // Not enough room to display anything if this is the case
        time_t now = time(NULL);
        struct tm *tm_now = localtime(&now);
        char timebuf[64];
        strftime(timebuf, sizeof(timebuf), "%H:%M:%S on %m/%d/%Y", tm_now);

        printf("Contents of %s on %s\n", directory_path, timebuf);

        display_seperator(cols);

        display_seperator(cols);

        printf("(truncated)\n");

        int i;
        for (i = 0; i < count; i++)
        {
            free(names[i]);
        }
        free(names);
        return 0;
    }

    // Print heading
    {
        time_t now = time(NULL);
        struct tm *tm_now = localtime(&now);
        char timebuf[64];
        strftime(timebuf, sizeof(timebuf), "%H:%M:%S on %m/%d/%Y", tm_now);
        printf("Contents of %s on %s\n", directory_path, timebuf);
    }

    // Full width seperator
    display_seperator(cols);

    // Define column widths, could be macros, but not really needed as its fixed
    const int col_name = 15;
    const int col_size = 8;
    const int col_type = 6;
    const int col_mode = 6;
    const int col_owner = 13;

    // Print column headings
    printf("%-*s %*s %-*s %4s %-*s %s\n",
           col_name, "NAME",
           col_size, "SIZE",
           col_type, "TYPE",
           "MODE", // 4 chars wide for the octal mode
           col_owner, "OWNER",
           "CONTENTS");

    display_seperator(cols);

    // Calculate the leftover columns for the contents field
    int fixed_width = col_name + col_size + col_type + col_mode + col_owner + 5;
    int contents_col = cols - fixed_width;
    if (contents_col < 10)
    {
        contents_col = 10;
    }

    int displayed = 0;
    int cleanup_iteration;
    int iteration = 0;
    for (iteration = 0; iteration < count; iteration++)
    {
        if (displayed >= max_display_entries)
        {
            // If we reached our vertical limit stop displaying
            break;
        }

        // Build full path for the user, so combine the buffers and lstat
        char full_path[1024];
        snprintf(full_path, sizeof(full_path), "%s/%s",
                 directory_path, names[iteration]);

        struct stat st;
        if (lstat(full_path, &st) < 0)
        {
            fprintf(stderr, "Cannot lstat(%s): %s\n",
                    full_path, strerror(errno));
            printf("%-*s ???     ???   ???   ???   [lstat error: %s]\n",
                   col_name, names[iteration], strerror(errno));
            displayed++;
            continue;
        }

        // Identify the file type and increment counters
        const char *ftype = file_type(st.st_mode);
        if (S_ISREG(st.st_mode))
        {
            file_count++;
        }
        else if (S_ISDIR(st.st_mode))
        {
            dir_count++;
        }
        else if (S_ISLNK(st.st_mode))
        {
            link_count++;
        }
        else
        {
            other_count++;
        }

        // Compute mode in octal
        int oct_mode = st.st_mode & 07777;

        // Get owner name
        char owner_buf[64];
        get_owner_name(st.st_uid, owner_buf, sizeof(owner_buf));

        // File size in bytes
        long long size_bytes = (long long)st.st_size;

        // Build the contents string
        char contents[512];
        contents[0] = '\0';

        if (S_ISDIR(st.st_mode))
        {
            snprintf(contents, sizeof(contents), "(directory)");
        }
        else if (S_ISLNK(st.st_mode))
        {
            char link_buf[512];
            if (read_link_target(full_path, link_buf, sizeof(link_buf)) == 0)
            {
                snprintf(contents, sizeof(contents), "-> %s", link_buf);
            }
            else
            {
                snprintf(contents, sizeof(contents),
                         "-> [readlink error: %s]", strerror(errno));
            }
        }
        else if (S_ISREG(st.st_mode))
        {
            // Read first line
            if (read_first_line(full_path, contents, sizeof(contents)) < 0)
            {
                snprintf(contents, sizeof(contents),
                         "[open/read error: %s]", strerror(errno));
            }
        }
        else
        {
            snprintf(contents, sizeof(contents), "(special)");
        }

        // Truncate contents if it exceeds contents_col (this is the resizing
        // mentioned for the window)
        if ((int)strlen(contents) > contents_col)
        {
            if (contents_col > 3)
            {
                contents[contents_col - 3] = '\0';
                strcat(contents, "...");
            }
            else
            {
                contents[0] = '\0';
            }
        }

        // Print the entry line
        printf("%-*s ", col_name, names[iteration]); // NAME
        printf("%*lldB ", col_size - 1, size_bytes); // SIZE (right align)
        printf("%-*s ", col_type, ftype);            // TYPE
        printf("%04o ", oct_mode);                   // MODE in octal
        printf("%-*s ", col_owner, owner_buf);       // OWNER
        printf("%s\n", contents);                    // CONTENTS

        displayed++;
    }

    display_seperator(cols);

    // If it is not possible to display them all truncate everything
    if (displayed < count)
    {
        printf("(truncated)\n");
    }
    else
    {
        printf("total: %d files, %d directories, and %d symlink(s), %d other\n",
               file_count, dir_count, link_count, other_count);
    }

    // Free up the name array
    for (cleanup_iteration = 0; cleanup_iteration < count; cleanup_iteration++)
    {
        free(names[cleanup_iteration]);
    }
    free(names);

    return displayed;
}

/**
 * @brief Main entry point. Usage: ./dirwatch <directory>
 *
 * Runs indefinitely until Ctrl-C, printing directory contents every 3 seconds.
 */
int main(int argc, char *argv[])
{
    // Catch SIGINT to exit
    signal(SIGINT, interrupt_handler);

    if (argc != 2)
    {
        fprintf(stderr, "Usage: %s <directory>\n", argv[0]);
        return 1;
    }

    // Is this an appropriate directory?
    struct stat st;
    if (stat(argv[1], &st) < 0)
    {
        fprintf(stderr, "Error: Cannot access '%s': %s\n",
                argv[1], strerror(errno));
        return 1;
    }
    if (!S_ISDIR(st.st_mode))
    {
        fprintf(stderr, "Error: '%s' is not a directory.\n", argv[1]);
        return 1;
    }

    const char *directory_path = argv[1];

    // Main loop: clear screen, print directory, sleep 3 seconds
    while (keep_running)
    {
        int rows, cols;

        get_terminal_size(&rows, &cols);

        clear_screen();

        print_directory_contents(directory_path, rows, cols);

        fflush(stdout);

        // Sleep for 3 seconds or until interrupted by Ctrl-C, do not
        // spin lock!
        {
            int timer;
            for (timer = 0; timer < 3; timer++)
            {
                if (!keep_running)
                {
                    fprintf(stdout, "Program exiting...");
                    break;
                }
                sleep(1);
            }
        }
    }

    return 0;
}