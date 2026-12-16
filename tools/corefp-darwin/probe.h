/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef COREFP_DARWIN_PROBE_H
#define COREFP_DARWIN_PROBE_H

#include <stdint.h>

struct CoreFPProbeResult {
    char error[256];
    int32_t jni_version;
    unsigned env_requests;
};

int corefp_probe(const char *image_path, int run_jni, struct CoreFPProbeResult *result);

#endif
