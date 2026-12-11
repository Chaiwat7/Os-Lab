#include <algorithm>
#include <cctype>
#include <dirent.h>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <vector>

namespace {

std::string trim(const std::string& s) {
    const std::string whitespace = " \t\r\n";
    const auto begin = s.find_first_not_of(whitespace);
    if (begin == std::string::npos) return "";
    const auto end = s.find_last_not_of(whitespace);
    return s.substr(begin, end - begin + 1);
}

std::string stripQuotes(std::string value) {
    value = trim(value);
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

// Look for lines like "key=value" or "key : value" in a file.
std::string findValueInFile(const std::string& path, const std::string& key) {
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) {
        const auto separator = line.find_first_of("=:");
        if (separator == std::string::npos) continue;
        if (trim(line.substr(0, separator)) != key) continue;
        return trim(line.substr(separator + 1));
    }
    return "";
}

std::string humanBytes(unsigned long long bytes) {
    static const char* units[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit + 1 < 6) {
        value /= 1024.0;
        ++unit;
    }
    std::ostringstream out;
    out << std::fixed << std::setprecision(unit == 0 ? 0 : 2)
        << value << " " << units[unit];
    return out.str();
}

void printHeader(const std::string& title) {
    std::cout << "\n=== " << title << " ===\n";
}

// 1. CPU name
std::string getCpuName() {
    std::ifstream file("/proc/cpuinfo");
    std::string line;
    while (std::getline(file, line)) {
        const auto separator = line.find(':');
        if (separator == std::string::npos) continue;
        const std::string key = trim(line.substr(0, separator));
        if (key == "model name" || key == "Hardware" || key == "Processor") {
            const std::string value = trim(line.substr(separator + 1));
            if (!value.empty()) return value;
        }
    }

    utsname info{};
    if (uname(&info) == 0) {
        return std::string("Unknown (") + info.machine + ")";
    }
    return "Unknown";
}

// 2. Memory
void showMemory() {
    std::ifstream file("/proc/meminfo");
    std::string line;
    unsigned long long totalKb = 0, freeKb = 0, availableKb = 0;
    while (std::getline(file, line)) {
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string key = trim(line.substr(0, colon));
        std::istringstream values(line.substr(colon + 1));
        unsigned long long amount = 0;
        values >> amount;
        if (key == "MemTotal") totalKb = amount;
        if (key == "MemFree") freeKb = amount;
        if (key == "MemAvailable") availableKb = amount;
    }

    if (totalKb == 0) {  // Fallback to sysinfo() if /proc/meminfo is unavailable.
        struct sysinfo info{};
        if (::sysinfo(&info) != 0) {
            std::cout << "Unable to read memory information.\n";
            return;
        }
        const auto scale = static_cast<unsigned long long>(info.mem_unit);
        totalKb = static_cast<unsigned long long>(info.totalram) * scale / 1024;
        freeKb = static_cast<unsigned long long>(info.freeram) * scale / 1024;
        availableKb = freeKb
                    + static_cast<unsigned long long>(info.bufferram) * scale / 1024;
    }

    if (availableKb == 0) availableKb = freeKb;
    const unsigned long long usedKb = totalKb > availableKb ? totalKb - availableKb : 0;
    const double usedPercent = totalKb ? 100.0 * usedKb / totalKb : 0.0;

    std::cout << "Total     : " << humanBytes(totalKb * 1024) << '\n'
              << "Available : " << humanBytes(availableKb * 1024) << '\n'
              << "Used      : " << humanBytes(usedKb * 1024)
              << " (" << std::fixed << std::setprecision(1) << usedPercent << "%)\n"
              << "Free      : " << humanBytes(freeKb * 1024) << '\n';
}

// 3. OS name and version
void showOperatingSystem() {
    const std::string prettyName = stripQuotes(findValueInFile("/etc/os-release", "PRETTY_NAME"));
    const std::string name = stripQuotes(findValueInFile("/etc/os-release", "NAME"));
    const std::string version = stripQuotes(findValueInFile("/etc/os-release", "VERSION"));

    utsname info{};
    if (uname(&info) == 0) {
        std::cout << "OS        : " << (prettyName.empty() ? name : prettyName) << '\n'
                  << "Version   : " << (version.empty() ? std::string("n/a") : version) << '\n'
                  << "Kernel    : " << info.sysname << " " << info.release << '\n'
                  << "Architecture: " << info.machine << '\n';
    } else {
        std::cout << "OS        : " << (prettyName.empty() ? "Unknown" : prettyName) << '\n'
                  << "Version   : " << (version.empty() ? "n/a" : version) << '\n';
    }
}

// 4. Storage
struct Filesystem {
    std::string mountPoint;
    std::string device;
    unsigned long long total = 0, used = 0, freeBytes = 0;
    double usedPercent = 0.0;
};

bool readFilesystem(const std::string& mountPoint, const std::string& device,
                    Filesystem& out) {
    struct statvfs stats{};
    if (statvfs(mountPoint.c_str(), &stats) != 0 || stats.f_blocks == 0) return false;

    const auto blockSize = static_cast<unsigned long long>(stats.f_frsize);
    out.mountPoint = mountPoint;
    out.device = device;
    out.total = static_cast<unsigned long long>(stats.f_blocks) * blockSize;
    out.freeBytes = static_cast<unsigned long long>(stats.f_bavail) * blockSize;
    out.used = out.total - static_cast<unsigned long long>(stats.f_bfree) * blockSize;
    out.usedPercent = out.total ? 100.0 * out.used / out.total : 0.0;
    return true;
}

void showStorage() {
    std::vector<Filesystem> filesystems;

    std::ifstream mounts("/proc/mounts");
    std::string line;
    std::vector<std::string> seenDevices;
    while (std::getline(mounts, line)) {
        std::istringstream fields(line);
        std::string device, mountPoint, type, options;
        if (!(fields >> device >> mountPoint >> type >> options)) continue;

        // Skip virtual/pseudo filesystems that do not represent real storage.
        if (type == "proc" || type == "sysfs" || type == "devtmpfs" ||
            type == "tmpfs" || type == "devpts" || type == "cgroup" ||
            type == "cgroup2" || type == "securityfs" || type == "pstore" ||
            type == "debugfs" || type == "tracefs" || type == "fusectl" ||
            type == "mqueue" || type == "hugetlbfs" || type == "autofs" ||
            type == "squashfs") {
            continue;
        }

        // Ignore bind mounts of individual files (e.g. /etc/hosts).
        struct stat status{};
        if (stat(mountPoint.c_str(), &status) != 0 || !S_ISDIR(status.st_mode)) continue;

        // Several mount points can share one device; report each device once.
        if (std::find(seenDevices.begin(), seenDevices.end(), device) != seenDevices.end()) {
            continue;
        }

        Filesystem fs;
        if (readFilesystem(mountPoint, device, fs)) {
            seenDevices.push_back(device);
            filesystems.push_back(fs);
        }
    }

    if (filesystems.empty()) {  // Fallback: at least report the root filesystem.
        Filesystem fs;
        if (readFilesystem("/", "root", fs)) filesystems.push_back(fs);
    }

    if (filesystems.empty()) {
        std::cout << "Unable to read storage information.\n";
        return;
    }

    std::cout << std::left << std::setw(28) << "Mount point"
              << std::setw(16) << "Device"
              << std::setw(14) << "Total"
              << std::setw(14) << "Used"
              << std::setw(14) << "Free" << "Use%\n"
              << std::string(86, '-') << '\n';
    for (const auto& fs : filesystems) {
        std::cout << std::left << std::setw(28) << fs.mountPoint
                  << std::setw(16) << fs.device
                  << std::setw(14) << humanBytes(fs.total)
                  << std::setw(14) << humanBytes(fs.used)
                  << std::setw(14) << humanBytes(fs.freeBytes)
                  << std::fixed << std::setprecision(1) << fs.usedPercent << "%\n";
    }
}

// 5. Running processes
struct Process {
    int pid = 0;
    std::string name;
    char state = '?';
    unsigned long rssKb = 0;
};

unsigned long readRssKb(const std::string& statusPath) {
    std::ifstream file(statusPath);
    std::string line;
    while (std::getline(file, line)) {
        if (line.rfind("VmRSS:", 0) == 0) {
            std::istringstream values(line.substr(6));
            unsigned long rss = 0;
            values >> rss;
            return rss;
        }
    }
    return 0;
}

std::vector<Process> listProcesses() {
    std::vector<Process> processes;
    DIR* directory = opendir("/proc");
    if (!directory) return processes;

    dirent* entry = nullptr;
    while ((entry = readdir(directory)) != nullptr) {
        const std::string name = entry->d_name;
        if (name.empty() ||
            !std::all_of(name.begin(), name.end(),
                         [](unsigned char c) { return std::isdigit(c) != 0; })) {
            continue;
        }

        const int pid = std::stoi(name);
        const std::string base = "/proc/" + name;
        Process process;
        process.pid = pid;

        std::ifstream comm(base + "/comm");
        std::getline(comm, process.name);
        process.name = trim(process.name);

        std::ifstream stat(base + "/stat");
        std::string statLine;
        std::getline(stat, statLine);
        const auto closeParen = statLine.rfind(')');
        if (closeParen != std::string::npos && closeParen + 2 < statLine.size()) {
            process.state = statLine[closeParen + 2];
        }

        process.rssKb = readRssKb(base + "/status");
        processes.push_back(process);
    }
    closedir(directory);

    std::sort(processes.begin(), processes.end(),
              [](const Process& a, const Process& b) { return a.pid < b.pid; });
    return processes;
}

void showProcesses() {
    const auto processes = listProcesses();
    std::cout << "Total processes: " << processes.size() << "\n\n";
    std::cout << std::left << std::setw(9) << "PID"
              << std::setw(26) << "Name"
              << std::setw(8) << "State"
              << "RSS\n"
              << std::string(55, '-') << '\n';
    for (const auto& process : processes) {
        std::cout << std::left << std::setw(9) << process.pid
                  << std::setw(26) << process.name
                  << std::setw(8) << process.state
                  << humanBytes(static_cast<unsigned long long>(process.rssKb) * 1024) << '\n';
    }
}

}  // namespace

int main() {
    std::cout << "-----------------------------\n"
              << "      System Information\n"
              << "-----------------------------\n";

    printHeader("1. CPU");
    std::cout << "Name: " << getCpuName() << '\n';

    printHeader("2. Memory");
    showMemory();

    printHeader("3. Operating System");
    showOperatingSystem();

    printHeader("4. Storage");
    showStorage();

    printHeader("5. Processes");
    showProcesses();

    return 0;
}
