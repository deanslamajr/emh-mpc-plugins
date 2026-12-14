/* The control for tools/test_plugin_load.sh: a .so with the defect of 2026-12-01, a plugin-sized TLS block (32 KB, as
 * Mod Runner's) reached with the initial-exec model. Both checks must fail it, or they cannot see the defect. */
static __thread char big[32768] __attribute__((tls_model("initial-exec")));
__attribute__((visibility("default"))) char *tls_control(void) { return big; }
