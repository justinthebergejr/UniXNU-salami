/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include "probe.h"

/* JNI Invocation Interface table through GetEnv. Only an unavailable VM is
 * modeled, so this can identify a request without impersonating Android. */
typedef const struct JniInvocation *JavaVM;
struct JniInvocation {
    void *reserved[3];
    int32_t (*destroy)(JavaVM *);
    int32_t (*attach)(JavaVM *, void **, void *);
    int32_t (*detach)(JavaVM *);
    int32_t (*get_env)(JavaVM *, void **, int32_t);
    int32_t (*attach_daemon)(JavaVM *, void **, void *);
};

struct ProbeVM {
    JavaVM table;
    unsigned requests;
};

static int32_t unavailable_env(JavaVM *vm, void **env, int32_t version)
{
    struct ProbeVM *probe = (struct ProbeVM *)vm;
    ++probe->requests;
    if (env) *env = NULL;
    fprintf(stderr, "JNI GetEnv requested version %#x\n", (unsigned)version);
    return -3; /* JNI_EVERSION */
}

static int32_t unavailable_vm(JavaVM *vm)
{
    (void)vm;
    return -1; /* JNI_ERR */
}

static int32_t unavailable_attach(JavaVM *vm, void **env, void *args)
{
    (void)vm;
    (void)args;
    if (env) *env = NULL;
    return -1;
}

int corefp_probe(const char *image_path, int run_jni, struct CoreFPProbeResult *result)
{
    *result = (struct CoreFPProbeResult){0};
    void *image = dlopen(image_path, RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
    if (!image) {
        snprintf(result->error, sizeof result->error, "dlopen: %s", dlerror());
        return -1;
    }
    int32_t (*on_load)(JavaVM *, void *) = (int32_t (*)(JavaVM *, void *))dlsym(image, "JNI_OnLoad");
    if (!on_load) {
        snprintf(result->error, sizeof result->error, "dlsym(JNI_OnLoad): %s", dlerror());
        dlclose(image);
        return -1;
    }
    if (run_jni) {
        static const struct JniInvocation unavailable = {
            {NULL, NULL, NULL}, unavailable_vm, unavailable_attach, unavailable_vm, unavailable_env, unavailable_attach
        };
        struct ProbeVM vm = {&unavailable, 0};
        result->jni_version = on_load(&vm.table, NULL);
        result->env_requests = vm.requests;
    }
    dlclose(image);
    return 0;
}
