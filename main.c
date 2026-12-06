#define _GNU_SOURCE
#include <linux/sched.h>
#include <sched.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <signal.h>
#include <wait.h>
#include <errno.h>
#include <linux/limits.h>
#include <sys/stat.h>
#include <sys/mount.h>

#define STACK_SIZE (1024*1024)
#define SA_NOFLAG 0

typedef void handler_t(int);

struct child_config {
    int argc;
    char *mount_dir;
    char *hostname;
    char *cpu;
    char *mem;
    char *pids;
    char cgroup[PATH_MAX];
    char **argv;
};

struct child_config config = {0};

handler_t *Signal(int signum, handler_t *handler, int flags)
{
    struct sigaction action, old_action;

    action.sa_handler = handler;
    sigemptyset(&action.sa_mask);
    if (flags != 0) action.sa_flags = flags;

    if (sigaction(signum, &action, &old_action) < 0) {
        perror("miniDocker → sigaction");
        return SIG_ERR;
    }
    return old_action.sa_handler;
}

int write_file(char *path, char *text) {
    int fd;

    if ((fd = open(path, O_WRONLY)) == -1) {
        perror("miniDocker -> open");
        return -1;
    }

    size_t size = strlen(text);
    if (write(fd, text, size) == -1) {
        perror("miniDocker -> write");
        return -1;
    }

    close(fd);
    return 0;
}

int cgroup_init(char *path, pid_t pid) {
    if (mkdir(path, 0755) == -1 && errno != EEXIST) {
        perror("miniDocker -> mkdir ");
        return -1;
    }

    if (write_file("/sys/fs/cgroup/cgroup.subtree_control", "+cpu +pids +memory") == -1) {
        fprintf(stderr, "miniDocker -> write_file: could not write\n");
        return -1;
    }

    snprintf(path,PATH_MAX, "/sys/fs/cgroup/minidocker/%d", pid);

    if (mkdir(path, 0755) == -1) {
        perror("miniDocker -> mkdir ");
        return -1;
    }

    snprintf(path,PATH_MAX, "/sys/fs/cgroup/minidocker/%s", "cgroup.subtree_control");

    if (write_file(path, "+cpu +pids +memory") == -1) {
        fprintf(stderr, "miniDocker -> write_file: could not write\n");
        return -1;
    }

    if (config.cpu != NULL) {
        snprintf(path,PATH_MAX, "/sys/fs/cgroup/minidocker/%d/%s", pid, "cpu.max");
        char *end;
        char buf[28];

        double f = strtod(config.cpu, &end);
        long q = f * 100000;
        snprintf(buf, sizeof(buf), "%ld %d", q, 100000);

        if (write_file(path, buf) == -1) {
            fprintf(stderr, "miniDocker -> write_file: could not write\n");
            return -1;
        }
    }

    if (config.pids != NULL) {
        snprintf(path,PATH_MAX, "/sys/fs/cgroup/minidocker/%d/%s", pid, "pids.max");
        if (write_file(path, config.pids) == -1) {
            fprintf(stderr, "miniDocker -> write_file: could not write\n");
            return -1;
        }
    }

    if (config.mem != NULL) {
        snprintf(path,PATH_MAX, "/sys/fs/cgroup/minidocker/%d/%s", pid, "memory.max");
        if (write_file(path, config.mem) == -1) {
            fprintf(stderr, "miniDocker -> write_file: could not write\n");
            return -1;
        }
    }

    snprintf(config.cgroup, PATH_MAX, "/sys/fs/cgroup/minidocker/%d/cgroup.procs", pid);

    return 0;
}

static int child_proc(void *args) {
    char path[PATH_MAX];
    struct child_config *c = args;

    if (write_file(c->cgroup, "0") == -1) {
        fprintf(stderr, "miniDocker -> write_file: could not write\n");
        return -1;
    }

    if (c->hostname != NULL) {
        size_t size = strlen(c->hostname);
        sethostname(c->hostname, size);
    }
    setpgid(0, 0);

    if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) == -1) {
        perror("miniDocker -> mount");
        return -1;
    }

    if (mount(c->mount_dir, c->mount_dir, NULL, MS_BIND, NULL) == -1) {
        perror("miniDocker -> mount");
        return -1;
    }

    snprintf(path, sizeof(path), "%s/old_root", c->mount_dir);
    if (mkdir(path, 0777) == -1 && errno != EEXIST) {
        perror("miniDocker -> mkdir");
        return -1;
    }

    if (syscall(SYS_pivot_root, c->mount_dir, path) < 0) {
        perror("miniDocker -> pivot_root");
        return -1;
    }

    if (chdir("/") < 0) {
        perror("miniDocker -> chroot");
        return -1;
    }

    if (mount("proc", "/proc", "proc", MS_NOSUID | MS_NOEXEC | MS_NODEV, NULL) == -1) {
        perror("miniDocker -> mount /proc");
        return -1;
    }

    if (umount2("/old_root", MNT_DETACH) == -1) {
        perror("miniDocker -> umount2");
        return -1;
    }

    if (rmdir("/old_root") == -1) {
        perror("miniDocker -> rmdir");
        return -1;
    }
    execvp(c->argv[0], c->argv);

    if (errno == ENOENT)
        fprintf(stderr, "Command '%s' not found.\n", c->argv[0]);
    else
        perror(c->argv[0]);
    return EXIT_FAILURE;

    return -1;
}

int container_init() {
    pid_t pid;
    static char stack[STACK_SIZE];
    char path[PATH_MAX];

    strcpy(path, "/sys/fs/cgroup/minidocker");
    if (cgroup_init(path, getpid()) == -1) {
        return -1;
    }

    if ((pid = clone(child_proc, stack+STACK_SIZE, CLONE_NEWPID | CLONE_NEWUTS | SIGCHLD | CLONE_NEWNS, &config)) == -1) {
        perror("miniDocker -> clone");
        return -1;
    }

    setpgid(pid,pid);
    tcsetpgrp(STDIN_FILENO, pid);

    int status;
    if ((waitpid(pid, &status, 0) == -1) ){
        perror("miniDocker -> waitpid");
        return -1;
    }
    Signal(SIGTTOU, SIG_IGN, SA_RESTART);
    tcsetpgrp(STDIN_FILENO, getpgid(0));
    int newStatus = 0;
    if (WIFEXITED(status)) {
        newStatus = WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        newStatus = 128+WTERMSIG(status);
    }

    return newStatus;
}

int main(int argc, char **argv) {
    int option;

    if (argc < 2) {
        fprintf(stderr, "miniDocker -> bad arguments\n");
        return 1;
    }

    //TODO add cgroup options c m p
    if (!strcmp(argv[1], "run")) {
        while ((option = getopt(argc-1, argv+1, "+n:m:p:c:")) != -1) {
            switch (option) {
                case 'n':
                    config.hostname = optarg;
                    break;
                case 'c':
                    config.cpu = optarg;
                    break;
                case 'm':
                    config.mem = optarg;
                    break;
                case 'p':
                    config.pids = optarg;
                    break;
                default:
                    fprintf(stderr, "miniDocker -> bad arguments\n");
                    return 1;
            }
        }

        if (argc-optind-2 <= 0) {
            fprintf(stderr, "miniDocker -> bad arguments\n");
            return 1;
        }

        config.mount_dir = argv[optind+1];
        config.argc = argc-optind-2;
        config.argv = &argv[optind+2];
        return container_init();
    }

    return 0;
}
