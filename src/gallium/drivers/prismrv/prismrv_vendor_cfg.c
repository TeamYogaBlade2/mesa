/*
 * Copyright 2026 PrismRV project
 * SPDX-License-Identifier: MIT
 */
#include "prismrv_vendor_cfg.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CFG_MAX_KEYS 64

static struct { char key[48]; uint32_t val; } entries[CFG_MAX_KEYS];
static unsigned n_entries;
static bool loaded;

static bool
parse_hex(const char *s, uint32_t *out)
{
   char *end;
   unsigned long v;

   while (isspace((unsigned char)*s))
      s++;
   if (!*s)
      return false;
   v = strtoul(s, &end, 16);
   while (isspace((unsigned char)*end))
      end++;
   if (end == s || *end)
      return false;
   *out = (uint32_t)v;
   return true;
}

void
prismrv_vk_cfg_load_text(const char *text)
{
   const char *p = text;

   n_entries = 0;
   while (*p && n_entries < CFG_MAX_KEYS) {
      char line[160];
      size_t n = strcspn(p, "\n");
      char *eq, *hash;
      uint32_t v;

      snprintf(line, sizeof(line), "%.*s", (int)(n < sizeof(line) - 1 ? n : sizeof(line) - 1), p);
      p += n + (p[n] == '\n');
      if ((hash = strchr(line, '#')))
         *hash = 0;
      if (!(eq = strchr(line, '=')))
         continue;
      *eq = 0;
      /* trim the key */
      for (char *k = line; *k; k++)
         if (isspace((unsigned char)*k)) { memmove(k, k + 1, strlen(k)); k--; }
      if (!*line || strlen(line) >= sizeof(entries[0].key) || !parse_hex(eq + 1, &v))
         continue;
      snprintf(entries[n_entries].key, sizeof(entries[0].key), "%s", line);
      entries[n_entries++].val = v;
   }
   loaded = true;
}

static void
load_file(void)
{
   const char *path = getenv("PRISMRV_CONF");
   FILE *f = fopen(path && *path ? path : "/etc/prismrv.conf", "r");
   char buf[4096];
   size_t n;

   loaded = true;
   if (!f)
      return;
   n = fread(buf, 1, sizeof(buf) - 1, f);
   fclose(f);
   buf[n] = 0;
   prismrv_vk_cfg_load_text(buf);
}

void
prismrv_vk_cfg_reset(void)
{
   loaded = false;
   n_entries = 0;
}

bool
prismrv_vk_cfg_get(const char *key, uint32_t *out)
{
   const char *e = getenv(key);

   if (e && *e && parse_hex(e, out))
      return true;
   if (!loaded)
      load_file();
   for (unsigned i = 0; i < n_entries; i++) {
      if (!strcmp(entries[i].key, key)) {
         *out = entries[i].val;
         return true;
      }
   }
   return false;
}
