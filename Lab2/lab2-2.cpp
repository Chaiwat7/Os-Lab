#include <iostream>
#include <string>
#include <cstring>
#include <cstdlib>
#include <cerrno>
#include <climits>
#include <unistd.h>
#include <sys/wait.h>
#include <chrono>
#include <thread>

using namespace std;

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

// Simulating child process behavior
void childProcess() {
    cout << "\n=== CHILD PROCESS ===" << endl;
    cout << "Child PID: " << getpid() << endl;
    cout << "Child is executing..." << endl;

    // Simulate some work
    for (int i = 1; i <= 3; i++) {
        cout << "Child: Working... " << i << "/3" << endl;
        this_thread::sleep_for(chrono::milliseconds(500));
    }

    cout << "Child: Completed execution" << endl;
    cout << "Child: Exiting with status 0" << endl;
}

// Get the absolute path of this executable (works from any working directory)
string getExecutablePath(const char* argv0) {
    char buf[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len > 0) {
        buf[len] = '\0';
        return string(buf);
    }
    return string(argv0);  // fallback
}

// Simulating parent process behavior
void parentProcess(pid_t childPid) {
    cout << "\n=== PARENT PROCESS ===" << endl;
    cout << "Parent PID: " << getpid() << endl;
    cout << "Created child with PID: " << childPid << endl;

    // Demonstrate parent can continue executing
    cout << "\nParent: Continuing execution while child runs..." << endl;
    for (int i = 1; i <= 3; i++) {
        cout << "Parent: Doing work... " << i << "/3" << endl;
        this_thread::sleep_for(chrono::milliseconds(700));
    }

    // Wait for child process to complete (like WaitForSingleObject on Windows)
    cout << "\nParent: Waiting for child process to finish..." << endl;

    int status = 0;
    pid_t result;
    do {
        result = waitpid(childPid, &status, 0);
    } while (result < 0 && errno == EINTR);

    if (result < 0) {
        perror("waitpid");
        return;
    }

    // Get child's exit status
    if (WIFEXITED(status)) {
        cout << "Parent: Child exited with status " << WEXITSTATUS(status) << endl;
    } else if (WIFSIGNALED(status)) {
        cout << "Parent: Child was terminated by signal " << WTERMSIG(status) << endl;
    } else {
        cout << "Parent: Child terminated abnormally" << endl;
    }

    cout << "Parent: All done!" << endl;
}

int main(int argc, char* argv[]) {
    // Check if this is the child process
    if (argc > 1 && string(argv[1]) == "child") {
        childProcess();
        return 0;  // Child exits here
    }

    // PARENT PROCESS CODE
    cout << "====================================" << endl;
    cout << "OS PROCESS CREATION DEMONSTRATION" << endl;
    cout << "====================================" << endl;
    cout << "\nConcepts Demonstrated:" << endl;
    cout << "1. Process Creation (fork + exec)" << endl;
    cout << "2. Parent-Child Relationship" << endl;
    cout << "3. Concurrent Execution" << endl;
    cout << "4. Process Synchronization (waitpid)" << endl;
    cout << "5. Exit Status Communication" << endl;
    cout << "====================================" << endl;

    // Get current executable path
    string exePath = getExecutablePath(argv[0]);

    cout << "\nParent: About to create child process..." << endl;
    cout << "Parent PID: " << getpid() << endl;

    // CREATE NEW PROCESS (fork + exec, analogous to CreateProcess on Windows)
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork failed");
        return 1;
    }

    if (pid == 0) {
        // ---- CHILD PROCESS ----
        // Replace the child's image with the same executable, passing "child"
        string childArg = "child";
        char* childArgv[] = {
            const_cast<char*>(exePath.c_str()),
            const_cast<char*>(childArg.c_str()),
            nullptr
        };

        execv(exePath.c_str(), childArgv);

        // execv only returns on error
        perror("execv failed");
        _exit(127);
    }

    // ---- PARENT PROCESS ----
    cout << "Parent: Child process created successfully!" << endl;

    // Parent continues execution
    parentProcess(pid);

    cout << "\n====================================" << endl;
    cout << "DEMONSTRATION COMPLETE" << endl;
    cout << "====================================" << endl;

    return 0;
}