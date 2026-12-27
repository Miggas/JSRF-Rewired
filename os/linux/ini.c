/* os/linux/ini.c -- jsrf_rewired.ini on Linux: read once and kept, written whole at each change (to a file
   beside it that then takes its place). Sections and keys whatever their case, as on Windows. */
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "../os.h"

static char s_path[PATH_MAX], *s_text;
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;

static char *load(void)
{
	FILE *f = fopen(s_path, "rb");
	char *t = NULL;
	long n;
	if (f == NULL)
		return NULL;
	if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) >= 0 && fseek(f, 0, SEEK_SET) == 0 && (t = malloc((size_t)n + 1)) != NULL)
		t[fread(t, 1, (size_t)n, f)] = 0;
	fclose(f);
	return t;
}
static int save(const char *text, size_t size)
{
	char temp[PATH_MAX + 8];
	FILE *f;
	int ok;
	snprintf(temp, sizeof temp, "%s.new", s_path);
	f = fopen(temp, "wb");
	if (f == NULL)
		return 0;
	ok = fwrite(text, 1, size, f) == size;
	ok = fclose(f) == 0 && ok;
	if (ok && rename(temp, s_path) == 0)
		return 1;
	remove(temp);
	return 0;
}

void os_ini_start(const char *defaults, int size)
{
	char old[PATH_MAX];
	snprintf(s_path, sizeof s_path, "%.4000sjsrf_rewired.ini", os_program_dir());
	/* its name up to p283: the player's settings, taken over */
	snprintf(old, sizeof old, "%.4000sjsrf_port.ini", os_program_dir());
	if (access(s_path, F_OK) != 0)
		rename(old, s_path);
	s_text = load();
	if (s_text == NULL) {
		s_text = malloc((size_t)size + 1);
		memcpy(s_text, defaults, (size_t)size);
		s_text[size] = 0;
		save(s_text, (size_t)size);
	}
}
int os_ini_ready(void) { return s_text != NULL; }

static const char *line_end(const char *p) { return p + strcspn(p, "\r\n"); }
static const char *next_line(const char *p)
{
	p = line_end(p);
	if (*p == '\r') p++;
	if (*p == '\n') p++;
	return p;
}
static const char *past_blanks(const char *p) { return p + strspn(p, " \t"); }

/* The value of a key: its start, or NULL. *place: where a new key of that section goes, NULL when there is
   no such section */
static const char *look(const char *section, const char *key, const char **place)
{
	const char *p, *q;
	const size_t ns = strlen(section), nk = strlen(key);
	int in = 0;
	*place = NULL;
	for (p = s_text; *p; p = next_line(p)) {
		q = past_blanks(p);
		if (*q == '[') {
			in = !strncasecmp(q + 1, section, ns) && q[1 + ns] == ']';
			if (in)
				*place = next_line(p);
		} else if (in && line_end(q) != q) {
			*place = next_line(p);
			if (!strncasecmp(q, key, nk) && *past_blanks(q + nk) == '=')
				return past_blanks(past_blanks(q + nk) + 1);
		}
	}
	return NULL;
}

void os_ini_get(const char *section, const char *key, const char *otherwise, char *out, int size)
{
	const char *place, *v;
	size_t n;
	pthread_mutex_lock(&s_lock);
	v = s_text != NULL ? look(section, key, &place) : NULL;
	n = v != NULL ? (size_t)(line_end(v) - v) : strlen(otherwise);
	while (v != NULL && n && (v[n - 1] == ' ' || v[n - 1] == '\t'))
		n--;
	if (n > (size_t)size - 1)
		n = (size_t)size - 1;
	memmove(out, v != NULL ? v : otherwise, n);
	out[n] = 0;
	pthread_mutex_unlock(&s_lock);
}

int os_ini_set(const char *section, const char *key, const char *value)
{
	const char *place, *v;
	char *t;
	size_t head, tail;
	int ok = 0;
	pthread_mutex_lock(&s_lock);
	if (s_text != NULL && (t = malloc(strlen(s_text) + strlen(section) + strlen(key) + strlen(value) + 16)) != NULL) {
		v = look(section, key, &place);
		if (v != NULL) {
			head = (size_t)(v - s_text);
			memcpy(t, s_text, head);
			strcpy(t + head, value);
			strcat(t + head, line_end(v));
		} else if (place != NULL) {
			head = (size_t)(place - s_text);
			memcpy(t, s_text, head);
			tail = head;
			if (head && t[head - 1] != '\n') { t[tail++] = '\r'; t[tail++] = '\n'; }   /* the file's last line, without its end */
			sprintf(t + tail, "%s=%s\r\n", key, value);
			strcat(t + tail, place);
		} else {
			head = strlen(s_text);
			memcpy(t, s_text, head);
			sprintf(t + head, "%s[%s]\r\n%s=%s\r\n", head && t[head - 1] != '\n' ? "\r\n" : "", section, key, value);
		}
		ok = save(t, strlen(t));
		free(s_text);
		s_text = t;
	}
	pthread_mutex_unlock(&s_lock);
	return ok;
}
