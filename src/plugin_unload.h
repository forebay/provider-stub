#ifndef CONNECTOR_STUB_PLUGIN_UNLOAD_H
#define CONNECTOR_STUB_PLUGIN_UNLOAD_H

/** Frees every ended activation, which nobody can hold anything of once the library is unloaded. */
void plugin_free_ended_activations(void);

#endif
