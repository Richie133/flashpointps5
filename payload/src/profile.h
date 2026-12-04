/* Flashpoint PS5 - the player's profile, kept on this PS5.
 * profile.json (name, bio and the app's layout choices), a picture,
 * ratings.json (stars per entry, Flashpoint or web) and uploaded .swf files.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

typedef struct {
  char id[24];
  char title[200];
  long long size;
  long long added; /* unix seconds */
} upload_t;

int profile_init(void);

/* {"profile":{...},"avatar":{"present":bool,"version":n},"ratings":[...],"uploads":n} */
char *profile_json(void);
/* Stores a JSON object from the app or the web page: name (40 chars), bio
 * (600) and layout (an object the app owns). 0, or -1 with err. */
int profile_save(const char *json, char *err, size_t errlen);

/* The picture: PNG, JPEG or GIF, at most 4 MB. */
int profile_avatar_path(char *out, size_t size);
int profile_set_avatar(const void *data, size_t len, char *err, size_t errlen);
int profile_clear_avatar(void);

/* Stars 1-5 for an entry; 0 removes the rating. key is a Flashpoint ID or a
 * web page's address. */
int rating_set(const char *key, const char *title, const char *source, int stars);
char *ratings_json(void);

/* Uploaded .swf files. upload_add moves `file` (a finished temporary file)
 * into the uploads folder. */
int upload_add(const char *file, const char *title, char *id_out, size_t id_size, char *err, size_t errlen);
int upload_delete(const char *id);
int upload_path(const char *id, char *out, size_t size);
int upload_title(const char *id, char *out, size_t size);
int uploads_list(upload_t **out); /* newest first; caller frees */
char *uploads_json(void);
