/* Flashpoint PS5 - the player's profile, kept on this PS5.
 * SPDX-License-Identifier: GPL-3.0-or-later */

#include "profile.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "../third_party/cjson/cJSON.h"
#include "util.h"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static const char *const k_pic_ext[] = {"png", "jpg", "gif"};

static void in_profile(char *out, size_t size, const char *name) { path_join(out, size, g_cfg.profile_path, name); }

static void uploads_dir(char *out, size_t size) { in_profile(out, size, "uploads"); }

int profile_init(void) {
  char d[FP_PATH_MAX];
  uploads_dir(d, sizeof d);
  return mkdirs(d);
}

/* A JSON file as cJSON, or a fresh value of the given kind. */
static cJSON *load_json(const char *name, int array) {
  char p[FP_PATH_MAX];
  in_profile(p, sizeof p, name);
  char *text = read_text_file(p, NULL);
  cJSON *v = text ? cJSON_Parse(text) : NULL;
  free(text);
  if (v && (array ? cJSON_IsArray(v) : cJSON_IsObject(v))) return v;
  cJSON_Delete(v);
  return array ? cJSON_CreateArray() : cJSON_CreateObject();
}

static int save_json(const char *name, cJSON *v) {
  char p[FP_PATH_MAX], tmp[FP_PATH_MAX + 8];
  in_profile(p, sizeof p, name);
  snprintf(tmp, sizeof tmp, "%s.tmp", p);
  char *text = cJSON_PrintUnformatted(v);
  if (!text) return -1;
  mkdirs_for_file(p);
  int rc = write_text_file(tmp, text);
  free(text);
  if (!rc) rc = rename(tmp, p);
  return rc;
}

/* ------------------------------------------------------------ picture */

int profile_avatar_path(char *out, size_t size) {
  for (int i = 0; i < 3; i++) {
    char name[24];
    snprintf(name, sizeof name, "avatar.%s", k_pic_ext[i]);
    in_profile(out, size, name);
    if (is_file(out)) return 0;
  }
  return -1;
}

int profile_clear_avatar(void) {
  char p[FP_PATH_MAX];
  while (!profile_avatar_path(p, sizeof p)) unlink(p);
  return 0;
}

int profile_set_avatar(const void *data, size_t len, char *err, size_t errlen) {
  const unsigned char *b = data;
  int kind = -1;
  if (len > 8 && !memcmp(b, "\x89PNG\r\n\x1a\n", 8)) kind = 0;
  else if (len > 3 && b[0] == 0xff && b[1] == 0xd8 && b[2] == 0xff) kind = 1;
  else if (len > 6 && (!memcmp(b, "GIF87a", 6) || !memcmp(b, "GIF89a", 6))) kind = 2;
  if (kind < 0) {
    snprintf(err, errlen, "The picture must be a PNG, JPEG or GIF file.");
    return -1;
  }
  if (len > 4u * 1024 * 1024) {
    snprintf(err, errlen, "The picture is bigger than 4 MB.");
    return -1;
  }
  pthread_mutex_lock(&g_lock);
  profile_clear_avatar();
  char name[24], p[FP_PATH_MAX];
  snprintf(name, sizeof name, "avatar.%s", k_pic_ext[kind]);
  in_profile(p, sizeof p, name);
  mkdirs_for_file(p);
  FILE *f = fopen(p, "wb");
  int rc = f && fwrite(data, 1, len, f) == len ? 0 : -1;
  if (f) fclose(f);
  pthread_mutex_unlock(&g_lock);
  if (rc) snprintf(err, errlen, "Couldn't save the picture.");
  return rc;
}

/* ------------------------------------------------------------ profile */

static void clip_str(cJSON *obj, const char *key, size_t max) {
  cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
  if (!cJSON_IsString(v)) {
    cJSON_DeleteItemFromObjectCaseSensitive(obj, key);
    return;
  }
  if (strlen(v->valuestring) > max) {
    size_t n = max;
    while (n > 0 && ((unsigned char)v->valuestring[n] & 0xc0) == 0x80) n--; /* whole UTF-8 characters */
    v->valuestring[n] = 0;
  }
}

int profile_save(const char *json, char *err, size_t errlen) {
  if (!json || strlen(json) > 16384) {
    snprintf(err, errlen, "The profile is too big.");
    return -1;
  }
  cJSON *in = cJSON_Parse(json);
  if (!cJSON_IsObject(in)) {
    cJSON_Delete(in);
    snprintf(err, errlen, "The profile isn't a JSON object.");
    return -1;
  }
  pthread_mutex_lock(&g_lock);
  cJSON *cur = load_json("profile.json", 0);
  static const char *const keys[] = {"name", "bio", "layout"};
  for (int i = 0; i < 3; i++) {
    cJSON *v = cJSON_DetachItemFromObjectCaseSensitive(in, keys[i]);
    if (!v) continue;
    cJSON_DeleteItemFromObjectCaseSensitive(cur, keys[i]);
    cJSON_AddItemToObject(cur, keys[i], v);
  }
  clip_str(cur, "name", 40);
  clip_str(cur, "bio", 600);
  cJSON *layout = cJSON_GetObjectItemCaseSensitive(cur, "layout");
  if (layout && !cJSON_IsObject(layout)) cJSON_DeleteItemFromObjectCaseSensitive(cur, "layout");
  int rc = save_json("profile.json", cur);
  cJSON_Delete(cur);
  pthread_mutex_unlock(&g_lock);
  cJSON_Delete(in);
  if (rc) snprintf(err, errlen, "Couldn't save the profile.");
  return rc;
}

char *profile_json(void) {
  pthread_mutex_lock(&g_lock);
  cJSON *root = cJSON_CreateObject();
  cJSON *p = load_json("profile.json", 0);
  if (!cJSON_IsString(cJSON_GetObjectItemCaseSensitive(p, "name"))) cJSON_AddStringToObject(p, "name", "Player");
  if (!cJSON_IsString(cJSON_GetObjectItemCaseSensitive(p, "bio"))) cJSON_AddStringToObject(p, "bio", "");
  if (!cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(p, "layout"))) cJSON_AddObjectToObject(p, "layout");
  cJSON_AddItemToObject(root, "profile", p);
  cJSON *av = cJSON_AddObjectToObject(root, "avatar");
  char path[FP_PATH_MAX];
  struct stat st;
  int has = !profile_avatar_path(path, sizeof path) && !stat(path, &st);
  cJSON_AddBoolToObject(av, "present", has);
  cJSON_AddNumberToObject(av, "version", has ? (double)st.st_mtime + (double)st.st_size / 1e9 : 0);
  if (has) cJSON_AddStringToObject(av, "type", strrchr(path, '.') + 1);
  cJSON_AddItemToObject(root, "ratings", load_json("ratings.json", 1));
  cJSON *ups = load_json("uploads/index.json", 1);
  cJSON_AddNumberToObject(root, "uploads", cJSON_GetArraySize(ups));
  cJSON_Delete(ups);
  pthread_mutex_unlock(&g_lock);
  char *out = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  return out ? out : str_dup("{}");
}

/* ------------------------------------------------------------ ratings */

int rating_set(const char *key, const char *title, const char *source, int stars) {
  if (!key || !key[0] || strlen(key) > 2000 || stars < 0 || stars > 5) return -1;
  pthread_mutex_lock(&g_lock);
  cJSON *list = load_json("ratings.json", 1);
  for (int i = cJSON_GetArraySize(list) - 1; i >= 0; i--) {
    cJSON *k = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(list, i), "key");
    if (cJSON_IsString(k) && !strcmp(k->valuestring, key)) cJSON_DeleteItemFromArray(list, i);
  }
  if (stars > 0) {
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "key", key);
    char t[200];
    str_lcpy(t, title ? title : "", sizeof t);
    cJSON_AddStringToObject(r, "title", t);
    str_lcpy(t, source ? source : "", sizeof t);
    cJSON_AddStringToObject(r, "source", t);
    cJSON_AddNumberToObject(r, "stars", stars);
    cJSON_AddNumberToObject(r, "at", (double)time(NULL));
    cJSON_InsertItemInArray(list, 0, r); /* newest first */
    while (cJSON_GetArraySize(list) > 2000) cJSON_DeleteItemFromArray(list, cJSON_GetArraySize(list) - 1);
  }
  int rc = save_json("ratings.json", list);
  cJSON_Delete(list);
  pthread_mutex_unlock(&g_lock);
  return rc;
}

char *ratings_json(void) {
  pthread_mutex_lock(&g_lock);
  cJSON *list = load_json("ratings.json", 1);
  pthread_mutex_unlock(&g_lock);
  char *out = cJSON_PrintUnformatted(list);
  cJSON_Delete(list);
  return out ? out : str_dup("[]");
}

/* ------------------------------------------------------------ uploads */

static int valid_id(const char *id) {
  if (!id || !id[0] || strlen(id) >= 24) return 0;
  for (const char *c = id; *c; c++) {
    if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'f'))) return 0;
  }
  return 1;
}

int upload_path(const char *id, char *out, size_t size) {
  if (!valid_id(id)) return -1;
  char d[FP_PATH_MAX], name[40];
  uploads_dir(d, sizeof d);
  snprintf(name, sizeof name, "%s.swf", id);
  path_join(out, size, d, name);
  return is_file(out) ? 0 : -1;
}

int upload_add(const char *file, const char *title, char *id_out, size_t id_size, char *err, size_t errlen) {
  FILE *f = fopen(file, "rb");
  unsigned char head[3] = {0};
  size_t got = f ? fread(head, 1, 3, f) : 0;
  if (f) fclose(f);
  if (got < 3 || !((head[0] == 'F' || head[0] == 'C' || head[0] == 'Z') && head[1] == 'W' && head[2] == 'S')) {
    snprintf(err, errlen, "That isn't a Flash (.swf) file.");
    return -1;
  }
  struct stat st;
  if (stat(file, &st)) {
    snprintf(err, errlen, "The upload went missing.");
    return -1;
  }
  static unsigned counter;
  char id[24];
  snprintf(id, sizeof id, "%08lx%04x", (unsigned long)time(NULL), __sync_fetch_and_add(&counter, 1) & 0xffff);
  char d[FP_PATH_MAX], name[40], dest[FP_PATH_MAX];
  uploads_dir(d, sizeof d);
  mkdirs(d);
  snprintf(name, sizeof name, "%s.swf", id);
  path_join(dest, sizeof dest, d, name);
  if (rename(file, dest) && copy_file(file, dest)) {
    snprintf(err, errlen, "Couldn't store the file.");
    return -1;
  }
  unlink(file);
  pthread_mutex_lock(&g_lock);
  cJSON *list = load_json("uploads/index.json", 1);
  cJSON *u = cJSON_CreateObject();
  cJSON_AddStringToObject(u, "id", id);
  char t[200];
  str_lcpy(t, title && title[0] ? title : "Untitled", sizeof t);
  cJSON_AddStringToObject(u, "title", t);
  cJSON_AddNumberToObject(u, "size", (double)st.st_size);
  cJSON_AddNumberToObject(u, "added", (double)time(NULL));
  cJSON_InsertItemInArray(list, 0, u);
  int rc = save_json("uploads/index.json", list);
  cJSON_Delete(list);
  pthread_mutex_unlock(&g_lock);
  str_lcpy(id_out, id, id_size);
  LOG("profile: uploaded %s (%s, %lld bytes)", t, id, (long long)st.st_size);
  return rc;
}

int upload_delete(const char *id) {
  char p[FP_PATH_MAX];
  if (!valid_id(id)) return -1;
  if (!upload_path(id, p, sizeof p)) unlink(p);
  pthread_mutex_lock(&g_lock);
  cJSON *list = load_json("uploads/index.json", 1);
  int found = 0;
  for (int i = cJSON_GetArraySize(list) - 1; i >= 0; i--) {
    cJSON *k = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(list, i), "id");
    if (cJSON_IsString(k) && !strcmp(k->valuestring, id)) {
      cJSON_DeleteItemFromArray(list, i);
      found = 1;
    }
  }
  int rc = found ? save_json("uploads/index.json", list) : -1;
  cJSON_Delete(list);
  pthread_mutex_unlock(&g_lock);
  return rc;
}

int uploads_list(upload_t **out) {
  pthread_mutex_lock(&g_lock);
  cJSON *list = load_json("uploads/index.json", 1);
  pthread_mutex_unlock(&g_lock);
  int n = cJSON_GetArraySize(list), k = 0;
  upload_t *u = calloc((size_t)(n ? n : 1), sizeof *u);
  for (int i = 0; u && i < n; i++) {
    cJSON *e = cJSON_GetArrayItem(list, i);
    cJSON *id = cJSON_GetObjectItemCaseSensitive(e, "id"), *t = cJSON_GetObjectItemCaseSensitive(e, "title");
    if (!cJSON_IsString(id) || !valid_id(id->valuestring)) continue;
    str_lcpy(u[k].id, id->valuestring, sizeof u[k].id);
    str_lcpy(u[k].title, cJSON_IsString(t) ? t->valuestring : "Untitled", sizeof u[k].title);
    u[k].size = (long long)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(e, "size"));
    u[k].added = (long long)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(e, "added"));
    k++;
  }
  cJSON_Delete(list);
  *out = u;
  return u ? k : 0;
}

int upload_title(const char *id, char *out, size_t size) {
  upload_t *u = NULL;
  int n = uploads_list(&u), rc = -1;
  for (int i = 0; i < n; i++) {
    if (!strcmp(u[i].id, id)) {
      str_lcpy(out, u[i].title, size);
      rc = 0;
    }
  }
  free(u);
  return rc;
}

char *uploads_json(void) {
  pthread_mutex_lock(&g_lock);
  cJSON *list = load_json("uploads/index.json", 1);
  pthread_mutex_unlock(&g_lock);
  char *out = cJSON_PrintUnformatted(list);
  cJSON_Delete(list);
  return out ? out : str_dup("[]");
}
