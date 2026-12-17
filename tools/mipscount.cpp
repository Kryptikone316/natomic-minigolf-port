// Adds up the MIPS instructions a program runs, from qemu's "-d in_asm,exec,nochain" log on standard input.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
int main() {
    static char line[4096];
    std::unordered_map<unsigned long long, unsigned> size;
    unsigned long long total = 0, start = 0; unsigned n = 0; bool in = false;
    while (fgets(line, sizeof line, stdin)) {
        if (!strncmp(line, "IN:", 3)) { in = true; n = 0; continue; }
        if (in) {
            if (line[0] == '0' && line[1] == 'x') { if (!n++) start = strtoull(line, nullptr, 16); continue; }
            if (n) size[start] = n;
            in = false;
        }
        if (!strncmp(line, "Trace", 5)) {
            const char* p = strchr(line, '[');
            if (p && (p = strchr(p, '/'))) { auto it = size.find(strtoull(p + 1, nullptr, 16)); if (it != size.end()) total += it->second; }
        }
    }
    printf("%llu\n", total);
}
