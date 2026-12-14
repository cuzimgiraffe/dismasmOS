#include "fs.h"
#include "compasm.h"
#include "wrk.h"
#include "ata.h"
#include "ntfs.h"
#include "string.h"
#include "vga.h"

static int g_syncing_ntfs = 0;

static struct fs_file files[FS_MAX_FILES];
static struct fs_change change_log[FS_MAX_CHANGES];
static size_t change_count = 0;

void fs_log_change(const char *type, const char *user, const char *filename) {
    if (change_count >= FS_MAX_CHANGES) {
        /* Shift older entries */
        for (size_t i = 0; i < FS_MAX_CHANGES - 1; i++) {
            change_log[i] = change_log[i + 1];
        }
        change_count = FS_MAX_CHANGES - 1;
    }
    strncpy(change_log[change_count].type, type, sizeof(change_log[change_count].type) - 1);
    change_log[change_count].type[sizeof(change_log[change_count].type) - 1] = '\0';

    strncpy(change_log[change_count].user, user, sizeof(change_log[change_count].user) - 1);
    change_log[change_count].user[sizeof(change_log[change_count].user) - 1] = '\0';

    strncpy(change_log[change_count].filename, filename, sizeof(change_log[change_count].filename) - 1);
    change_log[change_count].filename[sizeof(change_log[change_count].filename) - 1] = '\0';

    change_count++;
}

void fs_show_changes(void) {
    if (change_count == 0) {
        vga_puts("No filesystem changes recorded yet.\n");
        return;
    }
    for (size_t i = 0; i < change_count; i++) {
        const char *verb = "Viewed";
        if (strcmp(change_log[i].type, "EDITED") == 0) {
            verb = "Edited";
        } else if (strcmp(change_log[i].type, "DELETED") == 0) {
            verb = "Deleted";
        } else if (strcmp(change_log[i].type, "CREATED") == 0) {
            verb = "Created";
        }

        vga_puts("[");
        if (strcmp(change_log[i].type, "VIEW") == 0) {
            vga_set_color(VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
        } else if (strcmp(change_log[i].type, "EDITED") == 0) {
            vga_set_color(VGA_COLOR_YELLOW, VGA_COLOR_BLACK);
        } else if (strcmp(change_log[i].type, "CREATED") == 0) {
            vga_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
        } else {
            vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
        }
        vga_puts(change_log[i].type);
        vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
        vga_puts("]-[");
        vga_set_color(VGA_COLOR_LIGHT_BLUE, VGA_COLOR_BLACK);
        vga_puts(change_log[i].user);
        vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
        vga_puts("] - ");
        vga_puts(verb);
        vga_puts(" ");
        vga_puts(change_log[i].filename);
        vga_putchar('\n');
    }
}

void fs_resolve_path(const char *cwd, const char *path, char *out_path) {
    char temp[FS_MAX_PATH * 2];

    if (!path || path[0] == '\0') {
        if (!cwd || cwd[0] == '\0') {
            strcpy(out_path, "/");
        } else {
            strncpy(out_path, cwd, FS_MAX_PATH - 1);
            out_path[FS_MAX_PATH - 1] = '\0';
        }
        return;
    }

    if (path[0] == '/') {
        strncpy(temp, path, sizeof(temp) - 1);
        temp[sizeof(temp) - 1] = '\0';
    } else {
        if (!cwd || strcmp(cwd, "/") == 0) {
            temp[0] = '/';
            temp[1] = '\0';
            strncat(temp, path, sizeof(temp) - 2);
        } else {
            strncpy(temp, cwd, sizeof(temp) - 1);
            temp[sizeof(temp) - 1] = '\0';
            size_t clen = strlen(temp);
            if (clen < sizeof(temp) - 2) {
                temp[clen] = '/';
                temp[clen + 1] = '\0';
                strncat(temp, path, sizeof(temp) - clen - 2);
            }
        }
    }

    /* Normalize path components */
    char *comps[16];
    int comp_count = 0;
    char *p = temp;

    while (*p) {
        while (*p == '/') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        char *start = p;
        while (*p && *p != '/') {
            p++;
        }
        if (*p != '\0') {
            *p++ = '\0';
        }

        if (strcmp(start, ".") == 0) {
            continue;
        } else if (strcmp(start, "..") == 0) {
            if (comp_count > 0) {
                comp_count--;
            }
        } else {
            if (comp_count < 16) {
                comps[comp_count++] = start;
            }
        }
    }

    if (comp_count == 0) {
        strcpy(out_path, "/");
        return;
    }

    out_path[0] = '\0';
    for (int i = 0; i < comp_count; i++) {
        size_t len = strlen(out_path);
        if (len + 1 + strlen(comps[i]) < FS_MAX_PATH) {
            out_path[len] = '/';
            out_path[len + 1] = '\0';
            strcat(out_path, comps[i]);
        }
    }
}

static struct fs_file *fs_find_slot(void) {
    for (size_t i = 0; i < FS_MAX_FILES; i++) {
        if (!files[i].used) {
            return &files[i];
        }
    }
    return NULL;
}

struct fs_file *fs_find(const char *path) {
    if (!path) return NULL;
    for (size_t i = 0; i < FS_MAX_FILES; i++) {
        if (files[i].used && strcmp(files[i].path, path) == 0) {
            return &files[i];
        }
    }
    return NULL;
}

int fs_is_dir(const char *path) {
    if (!path) return 0;
    if (strcmp(path, "/") == 0) {
        return 1;
    }
    struct fs_file *f = fs_find(path);
    return (f && f->is_dir);
}

int fs_is_system(const char *path) {
    if (!path) return 0;
    if (strcmp(path, "/boot") == 0 || strncmp(path, "/boot/", 6) == 0 ||
        strcmp(path, "/krnl") == 0 || strncmp(path, "/krnl/", 6) == 0) {
        return 1;
    }
    struct fs_file *f = fs_find(path);
    return (f && f->is_system);
}

int fs_mkdir(const char *path) {
    if (!path || path[0] == '\0' || fs_find(path) != NULL || strcmp(path, "/") == 0) {
        return -1;
    }
    struct fs_file *f = fs_find_slot();
    if (!f) {
        return -1;
    }
    f->used = 1;
    f->is_dir = 1;
    f->size = 0;
    f->data[0] = '\0';
    if (strcmp(path, "/boot") == 0 || strncmp(path, "/boot/", 6) == 0 ||
        strcmp(path, "/krnl") == 0 || strncmp(path, "/krnl/", 6) == 0) {
        f->is_system = 1;
    } else {
        f->is_system = 0;
    }
    strncpy(f->path, path, FS_MAX_PATH - 1);
    f->path[FS_MAX_PATH - 1] = '\0';
    wrk_kv("VFS", "mkdir allocated directory node", path);
    return 0;
}

int fs_create(const char *path) {
    if (!path || path[0] == '\0' || fs_find(path) != NULL) {
        return -1;
    }
    if (!g_syncing_ntfs && ntfs_is_mounted() && strncmp(path, "/ntfs/", 6) == 0) {
        const char *sub = path + 6;
        if (sub[0] == '\0' || strchr(sub, '/') != NULL) {
            return -1;
        }
        if (ntfs_find_file(sub, NULL) != 0) {
            if (ntfs_create_file(sub) != 0) {
                return -1;
            }
        }
    }
    struct fs_file *f = fs_find_slot();
    if (!f) {
        return -1;
    }
    f->used = 1;
    f->is_dir = 0;
    f->size = 0;
    f->data[0] = '\0';
    if (strncmp(path, "/boot/", 6) == 0 || strncmp(path, "/krnl/", 6) == 0) {
        f->is_system = 1;
    } else {
        f->is_system = 0;
    }
    strncpy(f->path, path, FS_MAX_PATH - 1);
    f->path[FS_MAX_PATH - 1] = '\0';
    wrk_kv("VFS", "created file node", path);
    return 0;
}

int fs_write(const char *path, const char *data, size_t size) {
    if (!path || (!data && size > 0)) {
        return -1;
    }
    struct fs_file *file = fs_find(path);
    if (!file || file->is_dir) {
        return -1;
    }
    if (!g_syncing_ntfs && ntfs_is_mounted()) {
        if (strncmp(path, "/ntfs/", 6) == 0) {
            if (ntfs_write_or_create_file(path + 6, data, size) != 0) {
                return -1;
            }
        } else if (strcmp(path, "/etc/fstab") == 0) {
            static char tmp_fstab[FS_MAX_FILESIZE];
            size_t flen = (size < FS_MAX_FILESIZE - 1) ? size : (FS_MAX_FILESIZE - 1);
            memcpy(tmp_fstab, data, flen);
            tmp_fstab[flen] = '\0';
            (void)ntfs_persist_fstab(tmp_fstab);
        }
    }
    if (size >= FS_MAX_FILESIZE) {
        size = FS_MAX_FILESIZE - 1;
    }
    memcpy(file->data, data, size);
    file->data[size] = '\0';
    file->size = size;
    wrk_num("VFS", "wrote payload to RAMFS node", (int64_t)size, "bytes");
    return 0;
}

/* Delete file or empty directory */
int fs_delete(const char *path) {
    struct fs_file *file = fs_find(path);
    if (!file) {
        return -1;
    }
    if (file->is_dir) {
        /* Reject deleting non-empty directory */
        size_t plen = strlen(path);
        for (size_t i = 0; i < FS_MAX_FILES; i++) {
            if (files[i].used && &files[i] != file &&
                strncmp(files[i].path, path, plen) == 0 &&
                files[i].path[plen] == '/') {
                return -1;
            }
        }
    }
    wrk_kv("VFS", "unlinked node", path);
    file->used = 0;
    file->is_dir = 0;
    file->is_system = 0;
    file->path[0] = '\0';
    file->data[0] = '\0';
    file->size = 0;
    return 0;
}

static void print_pad(const char *s, int pad) {
    int len = (int)strlen(s);
    vga_puts(s);
    while (len < pad) {
        vga_putchar(' ');
        len++;
    }
}

static void print_hex_val(uint64_t val, int pad) {
    char hex[17];
    utoa_hex(val, hex);
    char buf[20];
    strcpy(buf, "0x");
    int z = 8 - (int)strlen(hex);
    for (int i = 0; i < z; i++) {
        strcat(buf, "0");
    }
    strcat(buf, hex);
    print_pad(buf, pad);
}

void fs_list(const char *dir_path, int show_size, int show_perm) {
    char base[FS_MAX_PATH];
    strncpy(base, dir_path, FS_MAX_PATH - 1);
    base[FS_MAX_PATH - 1] = '\0';

    size_t base_len = strlen(base);
    int is_root = (strcmp(base, "/") == 0);

    if (show_perm || show_size) {
        vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
        if (show_perm && show_size) {
            print_pad("Permissions", 14);
            print_pad("Rights", 18);
            print_pad("Size (KiB / B)", 18);
            print_pad("Size (Hex)", 14);
            vga_puts("Name\n");
            vga_puts("----------------------------------------------------------------------\n");
        } else if (show_perm) {
            print_pad("Permissions", 14);
            print_pad("Rights", 20);
            vga_puts("Name\n");
            vga_puts("--------------------------------------------------\n");
        } else {
            print_pad("Size (KiB / B)", 18);
            print_pad("Size (Hex)", 14);
            vga_puts("Name\n");
            vga_puts("--------------------------------------------------\n");
        }
        vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
    }

    size_t count = 0;

    for (size_t i = 0; i < FS_MAX_FILES; i++) {
        if (!files[i].used) {
            continue;
        }
        if (strcmp(files[i].path, base) == 0) {
            continue;
        }

        const char *rel_name = NULL;

        if (is_root) {
            if (files[i].path[0] == '/') {
                const char *after = files[i].path + 1;
                if (strchr(after, '/') == NULL) {
                    rel_name = after;
                }
            }
        } else {
            if (strncmp(files[i].path, base, base_len) == 0 && files[i].path[base_len] == '/') {
                const char *after = files[i].path + base_len + 1;
                if (strchr(after, '/') == NULL) {
                    rel_name = after;
                }
            }
        }

        if (!rel_name || *rel_name == '\0') {
            continue;
        }

        count++;

        int is_exec = (!files[i].is_dir && compasm_is_dasx(files[i].data, files[i].size));

        if (show_perm) {
            if (files[i].is_dir) {
                vga_set_color(VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
                print_pad("drwxr-xr-x", 14);
            } else if (files[i].is_system) {
                vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
                print_pad("-rwxr-xr-x", 14);
            } else if (is_exec) {
                vga_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
                print_pad("-rwxr-xr-x", 14);
            } else {
                vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
                print_pad("-rw-r--r--", 14);
            }
            vga_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
            print_pad("[root:admin rwx]", 18);
            vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
        }

        if (show_size) {
            if (files[i].is_dir) {
                vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
                print_pad("<DIR>", 18);
                print_pad("-", 14);
            } else {
                char sbuf[32];
                char nbuf[16];
                uint64_t kib = (files[i].size + 1023) / 1024;
                itoa((int)kib, nbuf);
                strcpy(sbuf, nbuf);
                strcat(sbuf, " KiB (");
                itoa((int)files[i].size, nbuf);
                strcat(sbuf, nbuf);
                strcat(sbuf, " B)");
                vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
                print_pad(sbuf, 18);
                print_hex_val(files[i].size, 14);
            }
        }

        if (files[i].is_dir) {
            vga_set_color(VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
            vga_puts(rel_name);
            vga_puts("/\n");
        } else if (files[i].is_system) {
            vga_set_color(VGA_COLOR_YELLOW, VGA_COLOR_BLACK);
            vga_puts(rel_name);
            vga_putchar('\n');
        } else if (is_exec) {
            vga_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
            vga_puts(rel_name);
            vga_putchar('\n');
        } else {
            vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
            vga_puts(rel_name);
            vga_putchar('\n');
        }
        vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
    }

    if (count == 0 && (show_perm || show_size)) {
        vga_puts("(empty directory)\n");
    }
}

size_t fs_used_bytes(void) {
    size_t total = 0;
    for (size_t i = 0; i < FS_MAX_FILES; i++) {
        if (files[i].used && !files[i].is_dir) {
            total += files[i].size;
        }
    }
    return total;
}

size_t fs_file_count(void) {
    size_t count = 0;
    for (size_t i = 0; i < FS_MAX_FILES; i++) {
        if (files[i].used && !files[i].is_dir) {
            count++;
        }
    }
    return count;
}

void fs_init(void) {
    memset(files, 0, sizeof(files));
    change_count = 0;

    /* Base directories */
    fs_mkdir("/home");
    fs_mkdir("/boot");
    fs_mkdir("/krnl");
    fs_mkdir("/shell");
    fs_mkdir("/etc");

    /* Boot files in /boot */
    fs_create("/boot/grub.cfg");
    const char *grub_cfg = "set timeout=5\nset default=0\nmenuentry \"dismasmOS 1.2 x86_64\" {\n    multiboot /krnl/kernel.bin\n    boot\n}\n";
    fs_write("/boot/grub.cfg", grub_cfg, strlen(grub_cfg));

    fs_create("/boot/boot.s");
    const char *boot_s = "[bits 32]\nglobal _start\n_start:\n    cli\n    jmp kernel_entry\n";
    fs_write("/boot/boot.s", boot_s, strlen(boot_s));

    /* Kernel files in /krnl */
    fs_create("/krnl/kernel.sys");
    const char *kernel_sys = "OS_NAME=dismasmOS\nVERSION=1.2\nARCH=x86_64\nMODE=LONG_MODE_64BIT\nKERNEL_BASE=0x00100000\nPAGING=IDENTITY_1GIB\n";
    fs_write("/krnl/kernel.sys", kernel_sys, strlen(kernel_sys));

    fs_create("/krnl/system.map");
    const char *sys_map = "00100000 T _start\n00100100 T kmain\n00101000 T idt_init\n00102000 T vga_init\n";
    fs_write("/krnl/system.map", sys_map, strlen(sys_map));

    /* Shell files in /shell */
    fs_create("/shell/sh.cfg");
    const char *sh_cfg = "PROMPT=root@admin@dismasmOS\nCOLOR=DEFAULT\nHISTORY=ENABLED\nAUTO_COMPLETE=OFF\n";
    fs_write("/shell/sh.cfg", sh_cfg, strlen(sh_cfg));

    fs_create("/shell/motd");
    const char *motd = "Welcome to dismasmOS 1.2 64-Bit Microkernel Shell.\nType 'help' for available commands.\n";
    fs_write("/shell/motd", motd, strlen(motd));

    fs_create("/shell/aliases");
    const char *aliases = "alias cls=clear\nalias lsf=ls\nalias dir=lsf\n";
    fs_write("/shell/aliases", aliases, strlen(aliases));

    /* Etc files in /etc */
    fs_create("/etc/os-release");
    const char *os_release = "NAME=\"dismasmOS\"\nVERSION=\"1.2\"\nID=dismasm\nPRETTY_NAME=\"dismasmOS 1.2 x86_64\"\n";
    fs_write("/etc/os-release", os_release, strlen(os_release));

    fs_create("/etc/hostname");
    const char *hostname = "dismasm-box\n";
    fs_write("/etc/hostname", hostname, strlen(hostname));

    fs_create("/etc/fstab");
    const char *fstab = "# <file system> <mount point> <type> <options>\nramfs           /             ramfs  rw,relatime 0 0\n";
    fs_write("/etc/fstab", fstab, strlen(fstab));

    /* Seed /home demo files */
    fs_create("/home/hello.asm");
    const char *hello_asm =
        "; dismasmOS x86_64 Assembly Demo\n"
        "; Build & run: compasm hello.asm -r\n"
        "section .data\n"
        "    msg db \"Hello from dismasmOS x86_64 ASM! Sum 1..10 = \", 0\n"
        "    nl  db 10, 0\n"
        "\n"
        "section .text\n"
        "    global _start\n"
        "_start:\n"
        "    ; Print greeting via int 0x80 (SYS_WRITE = 1)\n"
        "    mov rax, 5          ; SYS_SETCOLOR (light green)\n"
        "    mov rdi, 10\n"
        "    mov rsi, 0\n"
        "    int 0x80\n"
        "\n"
        "    mov rax, 1\n"
        "    lea rsi, [rel msg]\n"
        "    mov rdx, 0          ; 0 = null-terminated\n"
        "    int 0x80\n"
        "\n"
        "    ; Compute sum(1..10) = 55\n"
        "    mov rax, 0\n"
        "    mov rcx, 10\n"
        ".loop:\n"
        "    add rax, rcx\n"
        "    dec rcx\n"
        "    cmp rcx, 0\n"
        "    jne .loop\n"
        "\n"
        "    ; Print integer result (SYS_PRINT_INT = 2)\n"
        "    push rax\n"
        "    mov rdi, rax\n"
        "    mov rax, 2\n"
        "    int 0x80\n"
        "\n"
        "    mov rax, 1\n"
        "    lea rsi, [rel nl]\n"
        "    mov rdx, 0\n"
        "    int 0x80\n"
        "\n"
        "    pop rax             ; return 55 in RAX\n"
        "    ret\n";
    fs_write("/home/hello.asm", hello_asm, strlen(hello_asm));

    fs_create("/home/demo.py");
    const char *demo_py =
        "# dismasmOS Python Syntax Highlighting Sample\n"
        "def factorial(n):\n"
        "    result = 1\n"
        "    for i in range(1, n + 1):\n"
        "        result = result * i\n"
        "    return result\n"
        "\n"
        "if __name__ == \"__main__\":\n"
        "    print(\"5! =\", factorial(5))\n";
    fs_write("/home/demo.py", demo_py, strlen(demo_py));

    fs_create("/home/notes.txt");
    const char *notes_txt =
        "DISMASMOS QUICK START:\n"
        "======================\n"
        "- Compile & run ASM:  compasm hello.asm -r\n"
        "- Open ASM in editor: em hello.asm\n"
        "- Keep .o object:     compasm hello.asm -k -d\n"
        "- Run binary:         ./hello\n"
        "\n"
        "TIP: Press Left Alt inside 'em' for commands (;s ;wsc ;c ;r ;e ;h).\n"
        "NOTE: Lines with syntax/ASM errors are highlighted in RED.\n";
    fs_write("/home/notes.txt", notes_txt, strlen(notes_txt));
}

void fs_mount_ntfs(void) {
    if (!ntfs_is_mounted()) {
        return;
    }

    g_syncing_ntfs = 1;
    if (!fs_find("/ntfs")) {
        fs_mkdir("/ntfs");
    }

    static char fstab_disk[FS_MAX_FILESIZE];
    int64_t fstab_rd = ntfs_read_file(NTFS_PERSISTENT_FSTAB_FILE, fstab_disk, sizeof(fstab_disk) - 1);
    if (fstab_rd > 0) {
        fstab_disk[fstab_rd] = '\0';
        fs_write("/etc/fstab", fstab_disk, (size_t)fstab_rd);
    } else {
        const struct ntfs_volume_info *vinfo = ntfs_get_volume_info();
        const struct ata_drive_info *drv = ata_get_drive_info();
        const char *tag = (vinfo && vinfo->volume_label[0]) ? vinfo->volume_label : (drv ? drv->tag : "DISK");

        fstab_disk[0] = '\0';
        strcat(fstab_disk, "# /etc/fstab: static file system information (Linux UUID/LABEL persistence)\n");
        strcat(fstab_disk, "# <file system>          <mount point> <type> <options>                       <dump> <pass>\n");
        strcat(fstab_disk, "ramfs                    /             ramfs  rw,relatime                     0      0\n");
        strcat(fstab_disk, "UUID=");
        strcat(fstab_disk, vinfo ? vinfo->uuid_str : "0000000000000000");
        strcat(fstab_disk, "    /ntfs         ntfs   rw,sync,flush_ext,tag=");
        strcat(fstab_disk, tag);
        strcat(fstab_disk, "   0      1\n");

        fs_write("/etc/fstab", fstab_disk, strlen(fstab_disk));
        (void)ntfs_persist_fstab(fstab_disk);
    }

    struct ntfs_file_info entries[32];
    int count = ntfs_list_root(entries, 32);
    for (int i = 0; i < count; i++) {
        if (entries[i].is_directory) {
            continue;
        }
        if (strcmp(entries[i].name, NTFS_PERSISTENT_FSTAB_FILE) == 0) {
            continue;
        }
        char vpath[FS_MAX_PATH];
        strcpy(vpath, "/ntfs/");
        strncat(vpath, entries[i].name, FS_MAX_PATH - 7);

        if (!fs_find(vpath)) {
            if (fs_create(vpath) != 0) {
                continue;
            }
        }
        struct fs_file *f = fs_find(vpath);
        if (f) {
            size_t cap = FS_MAX_FILESIZE - 1;
            int64_t rd = ntfs_read_file(entries[i].name, f->data, cap);
            if (rd >= 0) {
                f->data[rd] = '\0';
                f->size = (size_t)rd;
            }
        }
    }
    g_syncing_ntfs = 0;
}
