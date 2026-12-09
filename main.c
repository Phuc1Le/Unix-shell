#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <stdbool.h>
#include <fcntl.h>
#include <signal.h>

#define MAX_JOBS 64
static volatile sig_atomic_t child_changed = 0;
typedef struct{
    char *argv[128];
    char *i_file;
    char *o_file;
    bool append;
} Command;

typedef enum{
    JOB_RUNNING,
    JOB_STOPPED
} JobState;

typedef struct{
    pid_t pid;
    pid_t pgid;
    JobState state;
} Job;

static void handle_sigchld(int signo){
    (void)signo; // explicit type cast to void that evaluates the variable signo and discards its value
    child_changed = 1;
}

void print_process_info(const char *who) {
    printf(
        "%s: PID=%ld, PPID=%ld, PGID=%ld, foreground PGID=%ld\n",
        who,
        (long)getpid(),
        (long)getppid(),
        (long)getpgrp(),
        (long)tcgetpgrp(STDIN_FILENO)
    );
    fflush(stdout);
}

int wait_for_child(pid_t pid) {
    int status;
    pid_t result;
    do {
        result = waitpid(pid, &status, 0);
    } while (result == -1 && errno == EINTR);
    if (result == -1) {
        perror("waitpid");
        return -1;
    }
    return 0;
}

bool is_operator(char *token){
    if(token == NULL) return false;
    if(strcmp(token, "&") == 0 || strcmp(token, ">") == 0 || strcmp(token, "<") == 0|| strcmp(token, ">>") == 0 || strcmp(token, "|") == 0) return true;
    return false;
}

int setup_redirection(const Command *cmd) {
    if(cmd->i_file != NULL){
        int fd = open(cmd->i_file, O_RDONLY);
        if(fd < 0){
            perror("open");
            return 1;
        }
        if(dup2(fd, STDIN_FILENO) == -1){
            perror("dup2");
            close(fd);
            return 1;
        }
        if(fd != STDIN_FILENO) close(fd);
    }
    if(cmd->o_file != NULL){
        int flags = O_WRONLY | O_CREAT;
        if(cmd->append) flags = flags | O_APPEND;
        else flags = flags | O_TRUNC;
        int fd = open(cmd->o_file, flags, 0644);
        if(fd < 0){
            perror("open");
            return 1;
        }
        if(dup2(fd, STDOUT_FILENO) == -1){
            perror("dup2");
            close(fd);
            return 1;
        }
        if(fd != STDOUT_FILENO) close(fd);
    }
    return 0;
}

int add_job(Job jobs[], int* job_count, pid_t pid, pid_t pgid, JobState state){
    if(*job_count >= MAX_JOBS){
        fprintf(stderr, "Job table full\n");
        return -1;
    }
    jobs[*job_count] = (Job){
        .pid = pid,
        .pgid = pgid,
        .state = state
    };
    (*job_count)++;
    return 0;
}
void remove_job(Job jobs[], int* job_count, pid_t pid){
    for(int i=0;i<(*job_count);i++){
        if((jobs[i].pid) == pid){
            for(int j=i;j<(*job_count);j++){
                jobs[j] = jobs[j+1];
            }
            (*job_count)--;
            return;
        }
    }
}
void print_jobs(const Job jobs[], int job_count) {
    for (int i = 0; i < job_count; i++) {
        printf("[%d] PID=%d PGID=%d %s\n",
               i + 1,
               (int)jobs[i].pid,
               (int)jobs[i].pgid,
               jobs[i].state == JOB_STOPPED
                   ? "Stopped"
                   : "Running");
    }
}

Job* find_stopped_job(Job jobs[], int job_count){
    for(int i=job_count-1;i>=0;i--){
        if(jobs[i].state == JOB_STOPPED){
            return &jobs[i];
        }
    }
    return NULL;
}

Job *find_last_job(Job jobs[], int job_count){
    if (job_count == 0)
        return NULL;
    return &jobs[job_count - 1];
}

Job *find_job_by_pid(Job jobs[], int job_count, pid_t pid) {
    for (int i = 0; i < job_count; i++) {
        if (jobs[i].pid == pid) {
            return &jobs[i];
        }
    }

    return NULL;
}

void shut_down_jobs(Job jobs[], int* job_count){
    for(int i=0;i<*job_count;i++){
        if(kill(-jobs[i].pgid, SIGKILL) == -1 && errno != ESRCH){
            perror("shutdown: kill");
        }
    }
    for(int i=0;i<*job_count;i++){
        int status;
        pid_t result;
        do{
            result = waitpid(jobs[i].pid, &status, 0);
        } while(result == -1 && errno == EINTR);
        if(result == -1 && errno != ECHILD){
            perror("shutdown: waitpid");
        }
    }
    *job_count = 0;
}
void reap_background(Job jobs[], int* job_count) {
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED)) > 0) {
        if (WIFEXITED(status) || WIFSIGNALED(status)) {
            printf("[process %d finished]\n", (int)pid);
            remove_job(jobs, job_count, pid);
        }
        else if (WIFSTOPPED(status)) {
            Job *job = find_job_by_pid(jobs, *job_count, pid);
            if (job != NULL) {
                job->state = JOB_STOPPED;
            }
        }
        else if (WIFCONTINUED(status)) {
            Job *job = find_job_by_pid(jobs, *job_count, pid);
            if (job != NULL) {
                job->state = JOB_RUNNING;
            }
        }
    }
    if (pid == -1 && errno != ECHILD) {
        perror("waitpid");
    }
}

int main(void){
    struct sigaction sa = {0};
    sa.sa_handler = SIG_IGN;
    sigemptyset(&sa.sa_mask);
    if(sigaction(SIGINT, &sa, NULL) == -1){
        perror("sigaction");
        return 1;
    }

    struct sigaction chld_sa = {0};
    chld_sa.sa_handler = handle_sigchld;
    sigemptyset(&chld_sa.sa_mask);
    if(sigaction(SIGCHLD, &chld_sa, NULL) == -1){
        perror("sigaction sigchld");
        return 1;
    }

    struct sigaction sa_ttou = {0};
    sa_ttou.sa_handler = SIG_IGN;
    sigemptyset(&sa_ttou.sa_mask);
    if(sigaction(SIGTTOU, &sa_ttou, NULL) == -1){
        perror("sigaction_ttou");
        return 1;
    }
    char command[1024];
    Job jobs[MAX_JOBS];
    int job_count = 0;
    pid_t shell_pgid = getpgrp(); // get terminal process group
    while(1){
        child_changed = 0;
        reap_background(jobs, &job_count);
        Command commands[2] = {0};
        printf("minishell> ");
        fflush(stdout);
        if (fgets(command, sizeof(command), stdin) == NULL) {
            if (ferror(stdin) && errno == EINTR){
                clearerr(stdin);
                continue;
            }
            if (feof(stdin)) break;
            perror("fgets");
            break;
        }
        command[strcspn(command, "\n")] = '\0';
        // char* args[64];
        int arg_c = 0;
        char* token = strtok(command, " \t");
        int is_next = -1;
        int cmd_idx = 0;
        bool mul_pipe = true;
        bool mis_cmd = false;
        bool is_ope = false;
        bool background = false;
        bool excess_arg = false;
        while(token != NULL){
            if(is_next == 0){
                if(is_operator(token)){
                    is_ope = true;
                    break;
                }
                commands[cmd_idx].i_file = token;
                is_next = -1;
            }
            else if(is_next == 1){
                if(is_operator(token)){
                    is_ope = true;
                    break;
                }
                commands[cmd_idx].o_file = token;
                commands[cmd_idx].append = false;
                is_next = -1;
            }
            else if(is_next == 2){
                if(is_operator(token)){
                    is_ope = true;
                    break;
                }
                commands[cmd_idx].o_file = token;
                commands[cmd_idx].append = true;
                is_next = -1;
            }
            else{
                if(strcmp(token, ">") == 0) is_next = 1; 
                else if(strcmp(token, ">>") == 0) is_next = 2;
                else if(strcmp(token, "<") == 0) is_next = 0;
                else if(strcmp(token, "|") == 0 ){
                    if (commands[cmd_idx].argv[0] == NULL) {
                        mis_cmd = true;
                        break;
                    }
                    if(cmd_idx == 1){
                        mul_pipe = false;
                        break;
                    }
                    cmd_idx++;
                    arg_c = 0;
                }
                else if(strcmp(token, "&") == 0){
                    background = true;
                    token = strtok(NULL, " \t");
                    if(token != NULL){
                        excess_arg = true;
                        fprintf(stderr, "minishell: arguments after & is not permitted\n");
                        break;
                    }
                }
                else{
                    if (arg_c >= 127) {
                        excess_arg = true;
                        fprintf(stderr, "minishell: too many arguments\n");
                        break;
                    }
                    commands[cmd_idx].argv[arg_c++] = token;
                }  
            }
            token = strtok(NULL, " \t");
        }
        if(excess_arg) continue; 
        if(is_next != -1){
            fprintf(stderr, "minishell: missing input or output file\n");
            continue;
        } 
        if(!mul_pipe){
            fprintf(stderr, "minishell: multiple pipes not supported\n");
            continue;
        }
        if(is_ope){
            fprintf(stderr, "minishell: wrong file format\n");
            continue;
        }
        for(int i=0;i<=cmd_idx;i++){
            if(commands[i].argv[0] == NULL){
                mis_cmd = true;
                break;
            }
        }
        if(mis_cmd){
            fprintf(stderr, "minishell: missing command\n");
            continue;
        }
        // printf("%d\n", background);
        if (cmd_idx == 0 && strcmp(commands[0].argv[0], "exit") == 0){
            if (commands[0].i_file != NULL || commands[0].o_file != NULL) {
                fprintf(stderr, "minishell: redirection not supported for exit\n");
                continue;
            }
            break;
        }
        if (cmd_idx == 0 && strcmp(commands[0].argv[0], "cd") == 0) {
            if (commands[0].i_file != NULL || commands[0].o_file != NULL) {
                fprintf(stderr, "minishell: redirection not supported for cd\n");
                continue;
            }
            const char *path = commands[0].argv[1] ? commands[0].argv[1] : getenv("HOME");
            if (path == NULL || chdir(path) == -1) {
                perror("cd");
            }
            continue;
        }
        if (cmd_idx == 0 && strcmp(commands[0].argv[0], "jobs") == 0) {
            print_jobs(jobs, job_count);
            continue;
        }
        if(cmd_idx == 0 && strcmp(commands[0].argv[0], "bg") == 0){
            Job* job = find_stopped_job(jobs, job_count);
            if(job == NULL){
                fprintf(stderr, "bg: no stopped job");
                continue;
            }
            if(kill(-job->pgid, SIGCONT) == -1){
                perror("bg: SIGCONT");
                continue;
            }
            job->state = JOB_RUNNING;
            printf("[%d] Running (PID=%d)\n", (int)job->pgid, (int)job->pid);
            continue;
        }
        if(cmd_idx == 0 && strcmp(commands[0].argv[0], "fg") == 0){
            Job* job = find_last_job(jobs, job_count);
            if (job == NULL) {
                fprintf(stderr, "fg: no jobs\n");
                continue;
            }
            pid_t pid = job->pid;
            pid_t pgid = job->pgid;
            bool stopped = (job->state == JOB_STOPPED);
            if(tcsetpgrp(STDIN_FILENO, pgid) == -1){
                perror("fg: tcsetpgrp");
                continue;
            }
            if(stopped){
                if(kill(-pgid, SIGCONT) == -1){
                    perror("fg: SIGCONT");
                    if(tcsetpgrp(STDIN_FILENO, shell_pgid) == -1){
                        perror("tcsetpgrp shell");
                    }
                    continue;
                }
                job->state=JOB_RUNNING;
            }
            int status;
            pid_t result;
            do{
                result = waitpid(pid, &status, WUNTRACED);
            } while(result == -1 && errno == EINTR);
            if(tcsetpgrp(STDIN_FILENO, shell_pgid) == -1){
                perror("tcsetpgrp shell");
            }
            if(result == -1){
                perror("fg: waitpid");
            }
            else if(WIFSTOPPED(status)){
                job->state = JOB_STOPPED;
                printf("Job %d stopped\n", (int)pgid);
            }
            else if(WIFEXITED(status) || WIFSIGNALED(status)){
                remove_job(jobs, &job_count, pid);
            }
            continue;
        }
        // Handle 2-command pipeline
        if(cmd_idx == 1){
            int pipefd[2];
            if(pipe(pipefd) == -1){
                perror("pipe");
                continue;
            }
            pid_t pid1 = fork();
            if(pid1 < 0){
                perror("fork");
                close(pipefd[0]);
                close(pipefd[1]);
                continue;
            }
            else if(pid1 == 0){
                sa.sa_handler = SIG_DFL;
                if(sigaction(SIGINT, &sa, NULL) == -1){
                    perror("sigaction");
                    _exit(1);
                }
                close(pipefd[0]);
                if(dup2(pipefd[1], STDOUT_FILENO) == -1){
                    perror("dup2");
                    _exit(1);
                }
                if(pipefd[1] != STDOUT_FILENO) close(pipefd[1]);
                if (setup_redirection(&commands[0]) == -1) _exit(1);
                execvp(commands[0].argv[0], commands[0].argv);
                int saved_errno = errno;
                perror("execvp");
                _exit(saved_errno == ENOENT ? 127 : 126);
            }

            pid_t pid2 = fork();
            if(pid2 < 0){
                perror("fork");
                close(pipefd[0]);
                close(pipefd[1]);
                kill(pid1, SIGTERM);
                if(wait_for_child(pid1) == -1){
                    continue;
                }
                continue;
            }
            else if(pid2 == 0){
                sa.sa_handler = SIG_DFL;
                if(sigaction(SIGINT, &sa, NULL) == -1){
                    perror("sigaction");
                    _exit(1);
                }
                close(pipefd[1]);
                if(dup2(pipefd[0], STDIN_FILENO) == -1){
                    perror("dup2");
                    _exit(1);
                }
                if(pipefd[0] != STDIN_FILENO) close(pipefd[0]);
                if (setup_redirection(&commands[1]) == -1) _exit(1);
                execvp(commands[1].argv[0], commands[1].argv);
                int saved_errno = errno;
                perror("execvp");
                _exit(saved_errno == ENOENT ? 127 : 126);
            }
            close(pipefd[0]);
            close(pipefd[1]);

            wait_for_child(pid1);
            wait_for_child(pid2);
            continue;
        }
        pid_t pid = fork();
        if(pid < 0){
            perror("fork");
            continue;
        }
        else if(pid == 0){
            if(setpgid(0,0) == -1){
                perror("setpgid");
                _exit(1);
            }
            if(!background){
                if(tcsetpgrp(STDIN_FILENO, getpgrp()) == -1){
                    perror("tcsetpgrp child");
                    _exit(1);
                }
            }
            // restore default signal handling
            sa.sa_handler = SIG_DFL;
            if (sigaction(SIGINT, &sa, NULL) == -1) {
                perror("sigaction SIGINT");
                _exit(1);
            }

            if (sigaction(SIGTTOU, &sa, NULL) == -1) {
                perror("sigaction SIGTTOU");
                _exit(1);
            }
            if (setup_redirection(&commands[0]) == -1)
                _exit(1);
            execvp(commands[0].argv[0], commands[0].argv);
            int saved_errno = errno;
            perror("execvp");
            _exit(saved_errno == ENOENT ? 127 : 126);
        }
        if(setpgid(pid,pid) == -1 && errno != EACCES){
            perror("setpgid parent");
        }
        
        if(!background){
            if(tcsetpgrp(STDIN_FILENO, pid) == -1){
                perror("tcsetpgrp child");
                if (kill(-pid, SIGKILL) == -1 && errno != ESRCH) {
                    perror("kill");
                }
                wait_for_child(pid);
                if (tcsetpgrp(STDIN_FILENO, shell_pgid) == -1) {
                    perror("tcsetpgrp shell");
                }
                
                continue;
            }
            else{
                int status;
                pid_t result;
                do{
                    result = waitpid(pid, &status, WUNTRACED);
                } while(result == -1 && errno == EINTR);
                if(tcsetpgrp(STDIN_FILENO, shell_pgid) == -1){
                    perror("tcsetpgrp shell");
                }
                fprintf(stderr,
                    "After reclaim: shell PGID=%ld, terminal PGID=%ld\n",
                    (long)shell_pgid,
                    (long)tcgetpgrp(STDIN_FILENO));
                if(result == -1){
                    perror("waitpid");
                }
                else if (WIFEXITED(status)) {
                    printf("Child %d exited normally and was reaped\n", pid);
                }
                else if (WIFSIGNALED(status)) {
                    printf("Child %d terminated by signal %d and was reaped\n",
                        pid, WTERMSIG(status));
                }
                else if (WIFSTOPPED(status)) {
                    printf("Child %d stopped, not terminated\n", pid);
                    add_job(jobs, &job_count, pid, pid, JOB_STOPPED);
                }
            }
        }
        else{
            if(add_job(jobs, &job_count, pid, pid, JOB_RUNNING) == 0){
                printf("[%d]\n", pid);
            }
        }
    }
    shut_down_jobs(jobs, &job_count);
    return 0;
}