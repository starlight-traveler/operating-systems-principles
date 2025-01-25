/**
 * @file dirwatch.c
 * @brief Almost done
 * @author Ryan Paillet
 * @date January 23, 2025
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/stat.h>
#include <pwd.h>
#include <fcntl.h>
#include <ctype.h>
#include <sys/ioctl.h>
#include <sys/types.h>

static volatile int keep_running = 1;

static void interrupt_handler(int sig)
{
    (void)sig;
    keep_running = 0;
}

static void clear_screen(void)
{
    printf("\033[H\033[J");
    fflush(stdout);
}

static void get_terminal_size(int *rows, int *cols)
{
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1)
    {
        *rows = 24;
        *cols = 80;
    }
    else
    {
        *rows = ws.ws_row > 0 ? ws.ws_row : 24;
        *cols = ws.ws_col > 0 ? ws.ws_col : 80;
    }
}

static void display_separator(int cols)
{
    for (int i = 0; i < cols; i++)
        putchar('-');
    putchar('\n');
}

static const char *file_type(mode_t mode)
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

static void get_owner_name(uid_t uid, char *owner, size_t n)
{
    struct passwd *pwd = getpwuid(uid);
    if (pwd)
        snprintf(owner, n, "%s", pwd->pw_name);
    else
        snprintf(owner, n, "%u", (unsigned)uid);
}

static int read_first_line(const char *file_path, char *buf, size_t max_len)
{
    int fd = open(file_path, O_RDONLY);
    if (fd < 0)
        return -1;

    size_t idx = 0;
    char c;
    ssize_t r;
    while (idx < max_len - 1 && (r = read(fd, &c, 1)) == 1)
    {
        if (c == '\n')
            break;
        buf[idx++] = isprint((unsigned char)c) ? c : '#';
    }
    buf[idx] = '\0';
    close(fd);
    return 0;
}

static int read_link_target(const char *path, char *buf, size_t n)
{
    ssize_t len = readlink(path, buf, n - 1);
    if (len < 0)
        return -1;
    buf[len] = '\0';
    return 0;
}

static void list_directory(const char *path, int rows, int cols)
{
    DIR *d = opendir(path);
    if (!d)
    {
        fprintf(stderr, "Unable to open '%s': %s\n", path, strerror(errno));
        return;
    }

    time_t now = time(NULL);
    char timebuf[64];
    strftime(timebuf, sizeof(timebuf), "%H:%M:%S on %m/%d/%Y", localtime(&now));
    printf("Directory listing for %s at %s\n", path, timebuf);
    display_separator(cols);

    printf("%-18s %8s %-6s %4s %-12s %s\n", "NAME", "SIZE", "TYPE", "MODE", "OWNER", "CONTENTS");
    display_separator(cols);

    struct dirent *ent;
    int displayed = 0;
    while ((ent = readdir(d)) != NULL)
    {
        if (displayed >= rows - 5)
            break;

        char full[1024];
        snprintf(full, sizeof(full), "%s/%s", path, ent->d_name);

        struct stat st;
        if (lstat(full, &st) != 0)
        {
            fprintf(stderr, "lstat('%s'): %s\n", full, strerror(errno));
            continue;
        }

        char owner[64];
        get_owner_name(st.st_uid, owner, sizeof(owner));

        char contents[256] = {0};
        if (S_ISDIR(st.st_mode))
        {
            snprintf(contents, sizeof(contents), "(directory)");
        }
        else if (S_ISLNK(st.st_mode))
        {
            char linkbuf[256];
            if (read_link_target(full, linkbuf, sizeof(linkbuf)) == 0)
                snprintf(contents, sizeof(contents), "-> %s", linkbuf);
            else
                snprintf(contents, sizeof(contents), "-> [readlink error]");
        }
        else if (S_ISREG(st.st_mode))
        {
            if (read_first_line(full, contents, sizeof(contents)) != 0)
                snprintf(contents, sizeof(contents), "[read error]");
        }
        else
        {
            snprintf(contents, sizeof(contents), "(special)");
        }

        printf("%-18s %7lldB %-6s %04o %-12s %s\n",
               ent->d_name,
               (long long)st.st_size,
               file_type(st.st_mode),
               (unsigned)(st.st_mode & 07777),
               owner,
               contents);

        displayed++;
    }

    display_separator(cols);
    if (ent != NULL)
        printf("(truncated)\n");

    closedir(d);
}

int main(int argc, char *argv[])
{
    if (argc != 2)
    {
        fprintf(stderr, "Usage: %s <directory>\n", argv[0]);
        return 1;
    }

    signal(SIGINT, interrupt_handler);

    while (keep_running)
    {
        int rows, cols;
        get_terminal_size(&rows, &cols);

        clear_screen();
        list_directory(argv[1], rows, cols);
        fflush(stdout);

        for (int i = 0; i < 3; i++)
        {
            if (!keep_running)
                break;
            sleep(1);
        }
    }

    return 0;
}
