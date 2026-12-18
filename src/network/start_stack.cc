#include <NetAPI.h>

void __cheri_compartment(SHARED_ETHERNET_START_COMPARTMENT) start_stack()
{
    network_start();
}
