#ifdef __cplusplus
extern "C" {
#endif
void fiber_switch(void *key, void (*run)(void *));             // key NULL: back to where main() runs
void fiber_end(void *key);
#ifdef __cplusplus
}
#endif
