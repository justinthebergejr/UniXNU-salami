/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include "probe.h"

int main(int argc, char **argv)
{
    if (argc < 2 || argc > 3 ||
        (argc == 3 && strcmp(argv[2], "--probe-jni") && strcmp(argv[2], "--fixture"))) {
        fprintf(stderr, "usage: %s DYLIB [--probe-jni|--fixture]\n", argv[0]);
        return 2;
    }
    if (argc == 3 && !strcmp(argv[2], "--fixture")) {
        void *image = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
        if (!image) {
            fprintf(stderr, "dlopen: %s\n", dlerror());
            return 1;
        }
        int (*run)(void) = (int (*)(void))dlsym(image, "fixture");
        if (!run || run() != 42) {
            fprintf(stderr, "ELF fixture execution failed\n");
            return 1;
        }
        dlclose(image);
        puts("ELF fixture returned 42");
        return 0;
    }
    struct CoreFPProbeResult result;
    if (corefp_probe(argv[1], argc == 3, &result) != 0) {
        fprintf(stderr, "%s\n", result.error);
        return 1;
    }
    puts("CoreFP mapped by dyld and JNI_OnLoad resolved");
    if (argc == 3) {
        printf("JNI_OnLoad returned %#x, GetEnv requests=%u\n", (unsigned)result.jni_version, result.env_requests);
        return result.jni_version == 0x00010006 ? 0 : 1;
    }
    return 0;
}
