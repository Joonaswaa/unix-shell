#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/types.h>

#define MAX_LINE 1024
#define MAX_ARGS 64
#define MAX_PATH 64

// Virheilmoitus vakio
const char *error_message = "An error has occurred\n";

// Globaali muuttuja pathille
char *path_dirs[MAX_PATH];
int path_count = 1;  // Aluksi vain /bin

// Funktioiden prototyypit
void shell_loop(FILE *input_stream);
void execute_command(char *line);
void execute_external(char *args[], char *redir_file);
void execute_parallel(char *line);
void execute_command_single(char *cmd);
void init_path(void);

// Alusta path
void init_path(void) {
    path_dirs[0] = "/bin";
    path_count = 1;
}

// Yhden komennon suoritus (ilman parallel-logiikkaa)
void execute_command_single(char *cmd) {
    char *args[MAX_ARGS];
    int arg_count = 0;
    char *redir_file = NULL;
    
    // Tarkista onko redirection
    char *redir_pos = strchr(cmd, '>');
    if (redir_pos != NULL) {
        *redir_pos = '\0';
        redir_file = strtok(redir_pos + 1, " \t");
        
        // Tarkista redirection virheet
        if (redir_file == NULL) {
            write(STDERR_FILENO, error_message, strlen(error_message));
            return;
        }
        char *extra = strtok(NULL, " \t");
        if (extra != NULL) {
            write(STDERR_FILENO, error_message, strlen(error_message));
            return;
        }
    }
    
    // Parsi komento
    char *token = strtok(cmd, " \t");
    while (token != NULL && arg_count < MAX_ARGS - 1) {
        args[arg_count++] = token;
        token = strtok(NULL, " \t");
    }
    args[arg_count] = NULL;
    
    if (arg_count == 0) {
        return;
    }
    
    // Built-in komennot
    if (strcmp(args[0], "exit") == 0) {
        if (arg_count != 1) {
            write(STDERR_FILENO, error_message, strlen(error_message));
            return;
        }
        exit(0);
    }
    else if (strcmp(args[0], "cd") == 0) {
        if (arg_count != 2) {
            write(STDERR_FILENO, error_message, strlen(error_message));
            return;
        }
        if (chdir(args[1]) != 0) {
            write(STDERR_FILENO, error_message, strlen(error_message));
        }
    }
    else if (strcmp(args[0], "path") == 0) {
        path_count = 0;
        for (int i = 1; i < arg_count; i++) {
            path_dirs[path_count++] = args[i];
        }
    }
    else {
        // Suorita ulkoinen komento
        execute_external(args, redir_file);
    }
}

// Suorita ulkoinen komento
void execute_external(char *args[], char *redir_file) {
    char full_path[256];
    int found = 0;
    
    // Jos polku on absoluuttinen tai suhteellinen
    if (args[0][0] == '/' || args[0][0] == '.') {
        if (access(args[0], X_OK) == 0) {
            found = 1;
            strcpy(full_path, args[0]);
        }
    } else {
        // Etsi suoritettava tiedosto pathista
        for (int i = 0; i < path_count; i++) {
            snprintf(full_path, sizeof(full_path), "%s/%s", path_dirs[i], args[0]);
            if (access(full_path, X_OK) == 0) {
                found = 1;
                break;
            }
        }
    }
    
    if (!found) {
        write(STDERR_FILENO, error_message, strlen(error_message));
        return;
    }
    
    pid_t pid = fork();
    if (pid == 0) {
        
        
        // Hoida redirection jos on
        if (redir_file != NULL) {
            FILE *file = fopen(redir_file, "w");
            if (file == NULL) {
                write(STDERR_FILENO, error_message, strlen(error_message));
                exit(1);
            }
            dup2(fileno(file), STDOUT_FILENO);
            dup2(fileno(file), STDERR_FILENO);
            fclose(file);
        }
        
        execv(full_path, args);
        // Jos tänne päästään, execv epäonnistui
        write(STDERR_FILENO, error_message, strlen(error_message));
        exit(1);
    } 
    else if (pid > 0) {
        // Vanhempi prosessi odottaa lapsen suorituksen loppuun
        wait(NULL);
    } 
    else {
        // Fork epäonnistui
        write(STDERR_FILENO, error_message, strlen(error_message));
    }
}

// Suorita rinnakkaiset komennot
void execute_parallel(char *line) {
    char *commands[MAX_ARGS];
    int cmd_count = 0;
    char *line_copy = strdup(line);
    
    // Erottele komennot &-merkillä
    char *cmd = strtok(line_copy, "&");
    while (cmd != NULL && cmd_count < MAX_ARGS - 1) {
        // Poista alussa ja lopussa oleva whitespace
        while (*cmd == ' ' || *cmd == '\t') cmd++;
        char *end = cmd + strlen(cmd) - 1;
        while (end > cmd && (*end == ' ' || *end == '\t')) {
            *end = '\0';
            end--;
        }
        
        if (strlen(cmd) > 0) {
            commands[cmd_count++] = strdup(cmd);
        }
        cmd = strtok(NULL, "&");
    }
    
    pid_t pids[MAX_ARGS];
    int process_count = 0;
    
    // Käynnistä kaikki komennot
    for (int i = 0; i < cmd_count; i++) {
        pid_t pid = fork();
        if (pid == 0) {
            // Childprocess suorittaa komennon
            execute_command_single(commands[i]);
            exit(0);
        } else if (pid > 0) {
            pids[process_count++] = pid;
        } else {
            write(STDERR_FILENO, error_message, strlen(error_message));
        }
    }
    
    // Odota kaikkia prosesseja
    for (int i = 0; i < process_count; i++) {
        waitpid(pids[i], NULL, 0);
    }
    
    // Vapauta muisti
    for (int i = 0; i < cmd_count; i++) {
        free(commands[i]);
    }
    free(line_copy);
}

// Pääkomentojen käsittelijä
void execute_command(char *line) {
    // Ohita tyhjät rivit
    if (strlen(line) == 0) {
        return;
    }
    
    // Tarkista onko parallel-komento
    if (strchr(line, '&') != NULL) {
        execute_parallel(line);
        return;
    }
    
    // Tavallinen komento
    execute_command_single(line);
}

// Shellin pääsilmukka
void shell_loop(FILE *input_stream) {
    char *line = NULL;
    size_t len = 0;
    ssize_t nread;
    
    while (1) {
        // Tulosta prompt vain interaktiivisessa moodissa
        if (input_stream == stdin) {
            printf("wish> ");
            fflush(stdout);
        }
        
        // Lue rivi
        if ((nread = getline(&line, &len, input_stream)) == -1) {
            free(line);
            exit(0);
        }
        
        // Poista newline
        if (line[nread-1] == '\n') {
            line[nread-1] = '\0';
        }
        
        execute_command(line);
    }
}

int main(int argc, char *argv[]) {
    // Tarkistetaan argumenttien määrä
    if (argc > 2) {
        write(STDERR_FILENO, error_message, strlen(error_message));
        exit(1);
    }
    
    init_path();
    
    FILE *input_stream = stdin;
    
    // Jos batch-tiedosto annettu
    if (argc == 2) {
        input_stream = fopen(argv[1], "r");
        if (input_stream == NULL) {
            write(STDERR_FILENO, error_message, strlen(error_message));
            exit(1);
        }
    }
    
    // Kutsutaan shellin pääsilmukkaa
    shell_loop(input_stream);
    
    if (input_stream != stdin) {
        fclose(input_stream);
    }
    
    return 0;
}