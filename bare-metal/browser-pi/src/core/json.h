// Finds things in JSON without copying it. Wrong JSON gives "not there"
#ifndef JSON_H
#define JSON_H
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
struct json { const char *at, *end; };                         // a value; at == NULL: not there
struct json json_whole(const char *text, size_t n);
struct json json_member(struct json object, const char *name);
struct json json_item(struct json array, int i);
size_t json_text(struct json string, char *to, size_t size);   // UTF-8 with a 0 behind it, cut off if there is no room. 0 also if it is no string
bool json_is(struct json string, const char *text);
#ifdef __cplusplus
}
#endif
#endif
