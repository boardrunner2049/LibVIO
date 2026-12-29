/* Private loader ABI. Models use only the domain-specific public headers. */
#pragma once

/* Each device is configured before its init. Order is the positive,
 * topological rank supplied by the host, independent of dlopen order. */
int vio_host_configure_v1(const char *device, const char *config_json, unsigned order);
int vio_host_start_v1(void);
void vio_host_finish_v1(void);
