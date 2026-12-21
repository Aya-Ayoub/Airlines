#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
using namespace std;

static string cur;
static long long v[4];
static int nv = 0;

static void flush_key() {
    if (cur.empty()) return;
    printf("%s\t", cur.c_str());
    for (int i = 0; i < nv; i++) {
        if (i) putchar(',');
        printf("%lld", v[i]);
    }
    putchar('\n');
}

int main() {
    ios::sync_with_stdio(false);
    string line;
    while (getline(cin, line)) {
        size_t t = line.find('\t');
        if (t == string::npos) continue;
        string key = line.substr(0, t);
        if (key != cur) {
            flush_key();
            cur = key;
            memset(v, 0, sizeof v);
            nv = (key[0] == 'C') ? 4 : 2;
        }
        const char* p = line.c_str() + t + 1;
        for (int i = 0; i < nv; i++) {
            char* e;
            v[i] += strtoll(p, &e, 10);
            p = (*e == ',') ? e + 1 : e;
        }
    }
    flush_key();
    return 0;
}