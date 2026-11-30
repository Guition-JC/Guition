#include "monitor_json.h"
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static void ws(const char **p) {
  while (isspace((unsigned char)**p))
    ++*p;
}
static int hex(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}
static bool string_end(const char **p) {
  ++*p;
  while (**p && **p != '"') {
    if ((unsigned char)**p < 32)
      return false;
    if (**p == '\\') {
      ++*p;
      if (**p == 'u') {
        for (int i = 0; i < 4; i++) {
          ++*p;
          if (hex(**p) < 0)
            return false;
        }
      } else if (!**p || !strchr("\"\\/bfnrt", **p))
        return false;
    }
    ++*p;
  }
  if (**p != '"')
    return false;
  ++*p;
  return true;
}
static bool value(MjDocument *d, const char **p, int depth) {
  ws(p);
  if (depth > 24 || d->count >= 2048)
    return false;
  int i = d->count++;
  MjToken *t = &d->tokens[i];
  *t = (MjToken){.start = (int)(*p - d->text), .type = **p};
  if (**p == '{' || **p == '[') {
    char end = **p == '{' ? '}' : ']';
    bool obj = **p == '{';
    ++*p;
    ws(p);
    if (**p != end)
      for (;;) {
        if (obj) {
          if (**p != '"' || !value(d, p, depth + 1))
            return false;
          ws(p);
          if (*(*p)++ != ':')
            return false;
        }
        if (!value(d, p, depth + 1))
          return false;
        ++t->count;
        ws(p);
        if (**p == end)
          break;
        if (**p != ',')
          return false;
        ++*p;
        ws(p);
      }
    ++*p;
  } else if (**p == '"') {
    if (!string_end(p))
      return false;
  } else if (!strncmp(*p, "true", 4))
    *p += 4;
  else if (!strncmp(*p, "false", 5))
    *p += 5;
  else if (!strncmp(*p, "null", 4)) {
    *p += 4;
    t->type = 'N';
  } else {
    const char *s = *p;
    if (**p == '-')
      ++*p;
    if (**p == '0')
      ++*p;
    else {
      if (**p < '1' || **p > '9')
        return false;
      while (isdigit((unsigned char)**p))
        ++*p;
    }
    if (**p == '.') {
      ++*p;
      if (!isdigit((unsigned char)**p))
        return false;
      while (isdigit((unsigned char)**p))
        ++*p;
    }
    if (**p == 'e' || **p == 'E') {
      ++*p;
      if (**p == '+' || **p == '-')
        ++*p;
      if (!isdigit((unsigned char)**p))
        return false;
      while (isdigit((unsigned char)**p))
        ++*p;
    }
    if (*p == s)
      return false;
    t->type = 'n';
  }
  t->end = (int)(*p - d->text);
  t->next = d->count;
  return true;
}
bool mj_parse(MjDocument *d, const char *s) {
  if (!d || !s)
    return false;
  d->text = s;
  d->count = 0;
  const char *p = s;
  if (!value(d, &p, 0))
    return false;
  ws(&p);
  return !*p;
}
int mj_get(const MjDocument *d, int obj, const char *key) {
  if (obj < 0 || obj >= d->count || d->tokens[obj].type != '{')
    return -1;
  int p = obj + 1;
  for (int n = 0; n < d->tokens[obj].count; n++) {
    MjToken t = d->tokens[p];
    int v = p + 1;
    if ((size_t)(t.end - t.start - 2) == strlen(key) &&
        !memcmp(d->text + t.start + 1, key, strlen(key)))
      return v;
    p = d->tokens[v].next;
  }
  return -1;
}
double mj_number(const MjDocument *d, int i) {
  if (i < 0 || i >= d->count || d->tokens[i].type != 'n')
    return NAN;
  double n = strtod(d->text + d->tokens[i].start, NULL);
  return isfinite(n) ? n : NAN;
}
bool mj_false(const MjDocument *d, int i) {
  return i >= 0 && i < d->count && d->tokens[i].type == 'f';
}
bool mj_string(const MjDocument *d, int i, char *out, size_t cap) {
  if (!cap)
    return false;
  out[0] = 0;
  if (i < 0 || i >= d->count || d->tokens[i].type != '"')
    return false;
  const char *p = d->text + d->tokens[i].start + 1,
             *end = d->text + d->tokens[i].end - 1;
  size_t n = 0;
  while (p < end) {
    uint32_t c = (unsigned char)*p++;
    if (c == '\\') {
      c = (unsigned char)*p++;
      if (c == 'u') {
        c = 0;
        for (int j = 0; j < 4; j++)
          c = c * 16 + hex(*p++);
        if (c >= 0xd800 && c <= 0xdbff) {
          if (end - p < 6 || p[0] != '\\' || p[1] != 'u')
            return false;
          p += 2;
          uint32_t lo = 0;
          for (int j = 0; j < 4; j++)
            lo = lo * 16 + hex(*p++);
          if (lo < 0xdc00 || lo > 0xdfff)
            return false;
          c = 0x10000 + ((c - 0xd800) << 10) + (lo - 0xdc00);
        } else if (c >= 0xdc00 && c <= 0xdfff)
          return false;
        unsigned char b[4];
        int k = 0;
        if (c < 0x80)
          b[k++] = c;
        else if (c < 0x800) {
          b[k++] = 0xc0 | (c >> 6);
          b[k++] = 0x80 | (c & 63);
        } else if (c < 0x10000) {
          b[k++] = 0xe0 | (c >> 12);
          b[k++] = 0x80 | ((c >> 6) & 63);
          b[k++] = 0x80 | (c & 63);
        } else {
          b[k++] = 0xf0 | (c >> 18);
          b[k++] = 0x80 | ((c >> 12) & 63);
          b[k++] = 0x80 | ((c >> 6) & 63);
          b[k++] = 0x80 | (c & 63);
        }
        if (!c || n + k >= cap)
          return false;
        for (int j = 0; j < k; j++)
          out[n++] = b[j];
        continue;
      } else {
        const char *a = "bfnrt", *b = "\b\f\n\r\t", *q = strchr(a, (char)c);
        if (q)
          c = b[q - a];
      }
    }
    if (n + 1 >= cap)
      return false;
    out[n++] = (char)c;
  }
  out[n] = 0;
  return true;
}
