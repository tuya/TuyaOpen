#pragma once

#include <stdbool.h>

int desk_buddy_factory_register_cli(void);

/* Boot task only, before netmgr and the normal audio/UI workers start. */
bool desk_buddy_factory_connect(void);
void desk_buddy_factory_run(void);
