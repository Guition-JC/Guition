#pragma once
#include <stdbool.h>
#include <stddef.h>
typedef struct {
  int start, end, next, count;
  char type;
} MjToken;
typedef struct {
  const char *text;
  MjToken tokens[2048];
  int count;
} MjDocument;
bool mj_parse(MjDocument *doc, const char *text);
int mj_get(const MjDocument *doc, int object, const char *key);
double mj_number(const MjDocument *doc, int token);
bool mj_string(const MjDocument *doc, int token, char *out, size_t capacity);
bool mj_false(const MjDocument *doc, int token);
