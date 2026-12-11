/*
 * process_status.c
 *
 * โปรแกรมตรวจสอบสถานะ Process ในระบบ Linux โดยอ่านข้อมูลจาก /proc
 * แล้วแสดงรายละเอียดของแต่ละ process ออกมาเป็นตาราง
 *
 * วิธี compile:
 *     gcc -Wall -Wextra -O2 -o process_status process_status.c
 *
 * วิธีใช้:
 *     ./process_status                 แสดงทุก process เรียงตาม PID
 *     ./process_status -s rss           เรียงตามหน่วยความจำ (มาก -> น้อย)
 *     ./process_status -s cpu -r        เรียงตาม CPU time (น้อย -> มาก)
 *     ./process_status -h               แสดง help
 *
 * คอลัมน์:
 *     PID      = หมายเลข process
 *     PPID     = หมายเลข process แม่
 *     USER     = เจ้าของ process
 *     STAT     = สถานะ (R/S/D/Z/T/I/X)
 *     THR      = จำนวน thread
 *     RSS(KB)  = หน่วยความจำที่ใช้จริง (Resident Set Size)
 *     CPU TIME = เวลาที่ใช้ CPU สะสม
 *     COMMAND  = ชื่อโปรแกรม
 */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <getopt.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#define NAME_LEN  64
#define USER_LEN  32
#define PATH_LEN  64
#define CMD_COL   28   /* ความกว้างคอลัมน์ COMMAND (ตัดชื่อที่ยาวเกิน) */

struct proc_info {
    pid_t pid;
    pid_t ppid;
    char  user[USER_LEN];
    char  state;
    char  name[NAME_LEN];
    long  threads;
    long  rss_kb;
    unsigned long long cpu_ticks;
};

enum sort_key {
    SORT_PID,
    SORT_PPID,
    SORT_USER,
    SORT_STATE,
    SORT_THREADS,
    SORT_RSS,
    SORT_CPU,
    SORT_NAME
};

static enum sort_key g_sort_key = SORT_PID;
static int g_reverse = 0;

/* ---------- ฟังก์ชันช่วยเหลือ ---------- */

/* ข้ามช่องว่างต้นบรรทัด */
static char *skip_ws(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    return s;
}

/* ตัด newline ท้ายบรรทัดออก */
static void chomp(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r'))
        s[--n] = '\0';
}

/* ตรวจว่าสตริงเป็นตัวเลขทั้งหมดหรือไม่ (ใช้กับชื่อโฟลเดอร์ใน /proc) */
static int all_digits(const char *s)
{
    if (*s == '\0')
        return 0;
    for (; *s; s++)
        if (!isdigit((unsigned char)*s))
            return 0;
    return 1;
}

/* แปลงสถานะตัวอักษรเป็นคำอธิบาย */
static const char *state_desc(char st)
{
    switch (st) {
    case 'R': return "Running";
    case 'S': return "Sleeping";
    case 'D': return "Uninterruptible sleep";
    case 'Z': return "Zombie";
    case 'T': return "Stopped";
    case 't': return "Tracing stop";
    case 'I': return "Idle (kernel thread)";
    case 'X': return "Dead";
    case 'x': return "Dead";
    default:  return "Unknown";
    }
}

/* แปลง CPU ticks เป็นข้อความ เช่น "1:23:45" หรือ "0:07" */
static void format_cpu(unsigned long long ticks, char *buf, size_t len)
{
    long hz = sysconf(_SC_CLK_TCK);
    if (hz <= 0)
        hz = 100;

    unsigned long long total = ticks / (unsigned long long)hz;
    unsigned long long h = total / 3600;
    unsigned long long m = (total % 3600) / 60;
    unsigned long long s = total % 60;

    if (h > 0)
        snprintf(buf, len, "%llu:%02llu:%02llu", h, m, s);
    else
        snprintf(buf, len, "%llu:%02llu", m, s);
}

/* ---------- อ่านข้อมูล process ---------- */

/*
 * อ่าน /proc/<pid>/status สำหรับ Name, State, Threads, VmRSS, Uid
 * อ่าน /proc/<pid>/stat สำหรับ PPID และ CPU time
 * คืนค่า 0 = สำเร็จ, -1 = อ่านไม่ได้ (process อาจจบไปแล้ว)
 */
static int read_proc_info(pid_t pid, struct proc_info *p)
{
    char path[PATH_LEN];
    char line[512];
    FILE *fp;
    int got_status = 0;
    unsigned int uid = 0;
    int got_uid = 0;

    memset(p, 0, sizeof(*p));
    p->pid = pid;
    p->state = '?';
    snprintf(p->name, sizeof(p->name), "?");
    snprintf(p->user, sizeof(p->user), "?");

    /* --- อ่าน status --- */
    snprintf(path, sizeof(path), "/proc/%d/status", (int)pid);
    fp = fopen(path, "r");
    if (!fp)
        return -1;

    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, "Name:", 5) == 0) {
            char *v = skip_ws(line + 5);
            chomp(v);
            snprintf(p->name, sizeof(p->name), "%s", v);
            got_status = 1;
        } else if (strncmp(line, "State:", 6) == 0) {
            char *v = skip_ws(line + 6);
            if (*v)
                p->state = *v;
        } else if (strncmp(line, "Threads:", 8) == 0) {
            p->threads = strtol(skip_ws(line + 8), NULL, 10);
        } else if (strncmp(line, "VmRSS:", 6) == 0) {
            p->rss_kb = strtol(skip_ws(line + 6), NULL, 10);
        } else if (strncmp(line, "Uid:", 4) == 0) {
            uid = (unsigned int)strtoul(skip_ws(line + 4), NULL, 10);
            got_uid = 1;
        }
    }
    fclose(fp);

    if (!got_status)
        return -1;

    /* แปลง UID เป็นชื่อผู้ใช้ */
    if (got_uid) {
        struct passwd *pw = getpwuid((uid_t)uid);
        if (pw)
            snprintf(p->user, sizeof(p->user), "%s", pw->pw_name);
        else
            snprintf(p->user, sizeof(p->user), "%u", uid);
    }

    /* --- อ่าน stat เพื่อเอา PPID และ CPU time --- */
    snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
    fp = fopen(path, "r");
    if (!fp)
        return -1;

    if (fgets(line, sizeof(line), fp)) {
        /*
         * รูปแบบ: pid (comm) state ppid ...
         * comm อาจมีช่องว่างหรือวงเล็บได้ จึงหาวงเล็บปิดตัวสุดท้าย
         */
        char *close_paren = strrchr(line, ')');
        if (close_paren) {
            char *rest = close_paren + 1;
            char *tok[32];
            int ntok = 0;

            /* แยกฟิลด์หลัง comm ด้วยช่องว่าง */
            char *saveptr = NULL;
            for (char *t = strtok_r(rest, " \t\n", &saveptr);
                 t && ntok < 32;
                 t = strtok_r(NULL, " \t\n", &saveptr)) {
                tok[ntok++] = t;
            }

            /* tok[0]=state, tok[1]=ppid, tok[11]=utime, tok[12]=stime */
            if (ntok > 12) {
                p->ppid = (pid_t)strtol(tok[1], NULL, 10);
                p->cpu_ticks = strtoull(tok[11], NULL, 10) +
                               strtoull(tok[12], NULL, 10);
                if (p->state == '?')
                    p->state = tok[0][0];
                if (p->threads == 0 && ntok > 17)
                    p->threads = strtol(tok[17], NULL, 10);
            }
        }
    }
    fclose(fp);

    return 0;
}

/* ---------- การเรียงลำดับ ---------- */

static int cmp_long(long long a, long long b)
{
    return (a > b) - (a < b);
}

static int compare_proc(const void *va, const void *vb)
{
    const struct proc_info *a = va;
    const struct proc_info *b = vb;
    int r = 0;

    switch (g_sort_key) {
    case SORT_PID:     r = cmp_long(a->pid, b->pid); break;
    case SORT_PPID:    r = cmp_long(a->ppid, b->ppid); break;
    case SORT_USER:    r = strcmp(a->user, b->user); break;
    case SORT_STATE:   r = (unsigned char)a->state - (unsigned char)b->state; break;
    case SORT_THREADS: r = cmp_long(a->threads, b->threads); break;
    case SORT_RSS:     r = cmp_long(a->rss_kb, b->rss_kb); break;
    case SORT_CPU:     r = cmp_long((long long)a->cpu_ticks,
                                    (long long)b->cpu_ticks); break;
    case SORT_NAME:    r = strcmp(a->name, b->name); break;
    }

    /* ถ้าเท่ากันให้เรียงตาม PID เพื่อให้ผลลัพธ์คงที่ */
    if (r == 0 && g_sort_key != SORT_PID)
        r = cmp_long(a->pid, b->pid);

    return g_reverse ? -r : r;
}

/* ---------- แสดงผลเป็นตาราง ---------- */

static void print_header(void)
{
    printf("%-7s %-7s %-12s %-5s %4s %10s %10s  %s\n",
           "PID", "PPID", "USER", "STAT", "THR", "RSS(KB)", "CPU TIME", "COMMAND");
    printf("%-7s %-7s %-12s %-5s %4s %10s %10s  %s\n",
           "-------", "-------", "------------", "-----", "----",
           "----------", "----------", "----------------------------");
}

static void print_row(const struct proc_info *p)
{
    char cpu[32];

    format_cpu(p->cpu_ticks, cpu, sizeof(cpu));

    printf("%-7d %-7d %-12.12s %-5c %4ld %10ld %10s  %.28s\n",
           (int)p->pid, (int)p->ppid, p->user, p->state,
           p->threads, p->rss_kb, cpu, p->name);
}

static void usage(const char *prog)
{
    printf("การใช้งาน: %s [ตัวเลือก]\n\n", prog);
    printf("ตัวเลือก:\n");
    printf("  -s, --sort KEY   เรียงตาม KEY: pid, ppid, user, state, threads,\n");
    printf("                   rss, cpu, name (ค่าเริ่มต้น: pid)\n");
    printf("  -r, --reverse    เรียงจากมากไปน้อย (กลับลำดับ)\n");
    printf("  -h, --help       แสดงข้อความช่วยเหลือนี้\n\n");
    printf("ตัวอย่าง:\n");
    printf("  %s\n", prog);
    printf("  %s -s rss\n", prog);
    printf("  %s -s cpu -r\n", prog);
}

/* ---------- main ---------- */

int main(int argc, char **argv)
{
    static const struct option long_opts[] = {
        { "sort",    required_argument, NULL, 's' },
        { "reverse", no_argument,       NULL, 'r' },
        { "help",    no_argument,       NULL, 'h' },
        { NULL, 0, NULL, 0 }
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "s:rh", long_opts, NULL)) != -1) {
        switch (opt) {
        case 's':
            if (strcmp(optarg, "pid") == 0)          g_sort_key = SORT_PID;
            else if (strcmp(optarg, "ppid") == 0)    g_sort_key = SORT_PPID;
            else if (strcmp(optarg, "user") == 0)    g_sort_key = SORT_USER;
            else if (strcmp(optarg, "state") == 0)   g_sort_key = SORT_STATE;
            else if (strcmp(optarg, "threads") == 0) g_sort_key = SORT_THREADS;
            else if (strcmp(optarg, "rss") == 0)     g_sort_key = SORT_RSS;
            else if (strcmp(optarg, "cpu") == 0)     g_sort_key = SORT_CPU;
            else if (strcmp(optarg, "name") == 0)    g_sort_key = SORT_NAME;
            else {
                fprintf(stderr, "ไม่รู้จักคีย์การเรียง: %s\n", optarg);
                return EXIT_FAILURE;
            }
            break;
        case 'r':
            g_reverse = 1;
            break;
        case 'h':
            usage(argv[0]);
            return EXIT_SUCCESS;
        default:
            usage(argv[0]);
            return EXIT_FAILURE;
        }
    }

    DIR *dir = opendir("/proc");
    if (!dir) {
        perror("opendir /proc");
        return EXIT_FAILURE;
    }

    struct proc_info *procs = NULL;
    size_t count = 0, capacity = 0;
    struct dirent *ent;

    while ((ent = readdir(dir)) != NULL) {
        if (!all_digits(ent->d_name))
            continue;

        pid_t pid = (pid_t)strtol(ent->d_name, NULL, 10);

        if (count == capacity) {
            size_t new_cap = capacity ? capacity * 2 : 64;
            struct proc_info *tmp = realloc(procs, new_cap * sizeof(*procs));
            if (!tmp) {
                perror("realloc");
                free(procs);
                closedir(dir);
                return EXIT_FAILURE;
            }
            procs = tmp;
            capacity = new_cap;
        }

        /* process อาจจบไปแล้วระหว่างอ่าน -> ข้ามไป */
        if (read_proc_info(pid, &procs[count]) == 0)
            count++;
    }
    closedir(dir);

    qsort(procs, count, sizeof(*procs), compare_proc);

    print_header();

    long total_rss = 0;
    int n_running = 0, n_sleeping = 0, n_zombie = 0;

    for (size_t i = 0; i < count; i++) {
        print_row(&procs[i]);

        total_rss += procs[i].rss_kb;
        if (procs[i].state == 'R') n_running++;
        else if (procs[i].state == 'S') n_sleeping++;
        else if (procs[i].state == 'Z') n_zombie++;
    }

    printf("\n");
    printf("Total: %zu processes | Running: %d | Sleeping: %d | Zombie: %d | "
           "Total RSS: %.1f MB\n",
           count, n_running, n_sleeping, n_zombie,
           (double)total_rss / 1024.0);

    printf("Legend: R=%s, S=%s, D=%s, Z=%s, T=%s, I=%s\n",
           state_desc('R'), state_desc('S'), state_desc('D'), state_desc('Z'),
           state_desc('T'), state_desc('I'));

    free(procs);
    return EXIT_SUCCESS;
}