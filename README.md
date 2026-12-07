# MiniShell — A Unix Shell in C

A lightweight Unix shell implemented from scratch in C to explore operating system fundamentals, including process creation, file descriptors, inter-process communication, signals, and job control.

## Features

- **Command execution:** Execute external programs using `fork()`, `execvp()`, and `waitpid()`.
- **Built-in commands:** Support for `cd`, `exit`, `jobs`, and `bg`.
- **I/O redirection:** Redirect standard input/output using `<`, `>`, and `>>`.
- **Pipelines:** Connect two commands using `|`, including combined I/O redirection.
- **Background execution:** Run commands asynchronously using `&`.
- **Signal handling:** Handle `SIGINT` (Ctrl+C) and `SIGCHLD` for child-process notifications.
- **Process groups:** Manage process groups and foreground terminal control using `setpgid()` and `tcsetpgrp()`.
- **Job tracking:** Track running background jobs and stopped foreground jobs, and clean up terminated processes.
- **Basic job control:** Suspend foreground jobs with Ctrl+Z and resume stopped jobs in the background using `bg`.

## Getting Started

**Requirements:** Linux or another compatible Unix-like environment and a C compiler.

Compile and run:

```bash
gcc -Wall -Wextra -o minishell main.c
./minishell
```

## Example Commands

```bash
# Basic execution
ls -l
cd ..

# I/O redirection
echo hello > output.txt
echo world >> output.txt
cat < output.txt

# Pipelines
ls | wc -l
cat < input.txt | sort > output.txt

# Background execution
sleep 30 &
jobs

# Job control
sleep 30
# Press Ctrl+Z to stop the foreground process
jobs
bg

# Exit
exit
```

## Concepts Explored

- Unix processes and parent-child relationships
- Process creation and execution: `fork()`, `execvp()`, `waitpid()`
- File descriptors and I/O redirection: `open()`, `dup2()`, `close()`
- Inter-process communication: `pipe()`
- Unix signals: `sigaction()`, `SIGINT`, `SIGCHLD`, `SIGTSTP`, `SIGCONT`
- Process groups and terminal control: `setpgid()`, `tcsetpgrp()`
- Background execution, zombie processes, and child reaping
- Basic job tracking and process state transitions

## Current Limitations

MiniShell is an educational project, not a fully POSIX-compliant shell.

- Pipelines currently support only two commands.
- Job control currently supports single-process jobs; pipeline job control is not yet implemented.
- The `fg` command and full foreground/background job management are still in development.
- Command parsing does not fully support quoting, escaping, variable expansion, or command substitution.
- Signal handling and job tracking are not yet fully race-free.

## Purpose

Built as a hands-on systems programming project to understand how Unix shells interact with the operating system, with an emphasis on processes, signals, file descriptors, and terminal job control.
