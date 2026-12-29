#include <assert.h>
#include "params.h"
int main(void)
{
    assert(contour_deny_udp_port(true, 443));
    assert(!contour_deny_udp_port(false, 443));
    assert(!contour_deny_udp_port(true, 53));
    assert(!contour_deny_udp_port(true, 8443));
    assert(!contour_deny_udp_port(true, 0));
    return 0;
}
