// The icon cache generation follows the renderer the kernel picks. Built by scripts/check-icon-cache-host.py.
#define ICON_CACHE_RESET_TEST 1
#include "../IconCacheReset.c"
#include <assert.h>

int main(void) {
    (void)clear_store; (void)stop_agent; (void)kMarker; (void)kStateDir;
    assert(icon_renderer("") == 3);
    assert(icon_renderer("debug=0x14e salami-safe=1") == 1);
    assert(icon_renderer("salami-safe=1 sheng-icons=2") == 2);
    assert(icon_renderer("sheng-icons=0 salami-safe=1") == 0);
    assert(icon_renderer("salami-safe=0") == 3);
    assert(icon_renderer("xsheng-icons=1 sheng-icons-old=1") == 3);
    puts("PASS icon cache renderer");
    return 0;
}
