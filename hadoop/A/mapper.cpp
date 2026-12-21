#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
using namespace std;

int main() {
    ios::sync_with_stdio(false);
    string s;
    while (getline(cin, s)) {
        if (!s.empty() && s.back() == '\r') s.pop_back();
        const char* f[12];
        int n = 0;
        f[n++] = s.c_str();
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] == ',') {
                s[i] = '\0';
                if (n < 12) f[n] = s.c_str() + i + 1;
                n++;
            }
        }
        if (n != 12) continue;                       // skip malformed lines
        int month = atoi(f[1]);
        int cancelled = atoi(f[9]);
        int dep = atoi(f[10]);
        int arr = atoi(f[11]);
        if (month < 1 || month > 12) continue;
        if (strlen(f[4]) != 2 || strlen(f[6]) != 3) continue;
        if (cancelled) {
            printf("C,%s,%d\t1,1,0,0\n", f[4], month);
        } else {
            printf("C,%s,%d\t1,0,%d,%d\n", f[4], month, dep, arr);
            printf("A,%s\t1,%d\n", f[6], dep);
        }
    }
    return 0;
}