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

#define STACK_SIZE (1024*1024)
#define SA_NOFLAG 0

typedef void handler_t(int);

struct child_config {
    int argc;
    char *hostname;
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
        perror("gbsh → sigaction");
        return SIG_ERR;
    }
    return old_action.sa_handler;
}

static int child_proc(void *args) {
    struct child_config *c = args;
    if (c->hostname != NULL) {
        size_t size = strlen(c->hostname);
        sethostname(c->hostname, size);
    }
    setpgid(0, 0);
    execvp(c->argv[0], c->argv);

    if (errno == ENOENT)
        fprintf(stderr, "Command '%s' not found.\n", c->argv[0]);
    else
        perror(c->argv[0]);
    return EXIT_FAILURE;

    return 0;
}

int container_init() {
    pid_t pid;
    static char stack[STACK_SIZE];

    if ((pid = clone(child_proc, stack+STACK_SIZE, CLONE_NEWPID | CLONE_NEWUTS | SIGCHLD, &config)) == -1) {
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
        newStatus = 128+WTERMSIG(status);  //TODO VERIFY IF CTRL+Z
    }

    return newStatus;
}

int main(int argc, char **argv) {
    int option;

    if (argc < 2) {
        fprintf(stderr, "miniDocker -> bad arguments\n");
        return 1;
    }

    if (!strcmp(argv[1], "run")) {
        while ((option = getopt(argc-1, argv+1, "+n:m:p:c:")) != -1) {
            switch (option) {
                case 'n':
                    config.hostname = optarg;
                    break;
                default:
                    fprintf(stderr, "miniDocker -> bad arguments\n");
                    return 1;
            }
        }

        config.argc = argc-optind-1;
        config.argv = &argv[optind+1];
        return container_init();
    }

    return 0;
}
