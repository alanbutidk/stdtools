/* Universal code for reading and writing to clipboards.
 * Copyright (c) 2026 Alan. All Rights Reserved.
 *
 * Usage:
 * clipb r > what_did_i_copy.txt
 * clipb w < what_did_i_copy.txt
 * clipb c # Clear the clipboard
 * clipb gh # Get clipboard history
 * clipb rh # Reset/Remove clipboard history
 * clipb gh | clipb w # Get clipboard history and write it to clipboard (now)
 * clipb csh # Copy self help message (self means clipb)
 * clipb csv # Copy self version message (self meaans clipb)
 * clipb ctb # Convert clipboard output to binary format (1 and 0)
 * clipb cth # Convert clipboard output to hex format (0x..)
 * clipb ctu # Convert output to unicode (Print emoji's and stuff from other
 * languages) clipb -h/--help # Print help and exit. clipb -v/--version # Print
 * version and exssit.
 */

#if defined(__MINGW32__) && !defined(__USE_MINGW_ANSI_STDIO)
#define __USE_MINGW_ANSI_STDIO 1
#endif

#include "../Headers/os.h"
#include <limits.h>

#if OS_IS == 1
#include <fcntl.h>
#define IS_TTY(f) _isatty(_fileno(f))
#else
#define IS_TTY(f) isatty(fileno(f))
#if !defined(__APPLE__)
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <sys/select.h>
#endif
#endif

#define CLIPB_VERSION "1.1.0"
#define HISTORY_MAX 100
#define ENTRY_SANITY_LIMIT ((unsigned long long)1 << 28)

void EnableVT100IFPossible(void) {
#if OS_IS == 1
  HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD dwMode = 0;

#endif
}
static const char HELP_TEXT[] =
    "clipb\n"
    "\n"
    "Usage:\n"
    "  clipb r          Read clipboard to stdout\n"
    "  clipb w          Write stdin to clipboard\n"
    "  clipb c          Clear the clipboard\n"
    "  clipb gh         Get clipboard history (newest first)\n"
    "  clipb rh         Reset/remove clipboard history\n"
    "  clipb csh        Copy this help message to the clipboard\n"
    "  clipb csv        Copy the version message to the clipboard\n"
    "  clipb ctb        Print clipboard as binary (1 and 0)\n"
    "  clipb cth        Print clipboard as hex (0x..)\n"
    "  clipb ctu        Print clipboard as unicode (emoji, other languages)\n"
    "  clipb watch      Record every clipboard change into history\n"
    "  clipb -h, --help     Print this help and exit\n"
    "  clipb -v, --version  Print version and exit\n"
    "\n"
    "Usage examples of clipb:\n"
    "clipb r > what_did_i_copy.txt\n"
    "clipb w < what_did_i_copy.txt\n"
    "clipb gh | clipb w\n";

static const char VERSION_TEXT[] =
    "clipb " CLIPB_VERSION "\n"
    "Copyright (c) 2026 Alan. All Rights Reserved.\n";

static char *read_all(FILE *f, size_t *out_len) {
  size_t cap = 4096, len = 0;
  char *buf = malloc(cap);
  if (!buf)
    return NULL;
  for (;;) {
    if (cap - len < 2) {
      cap *= 2;
      char *t = realloc(buf, cap);
      if (!t) {
        free(buf);
        return NULL;
      }
      buf = t;
    }
    size_t n = fread(buf + len, 1, cap - len - 1, f);
    if (n == 0)
      break;
    len += n;
  }
  buf[len] = '\0';
  if (out_len)
    *out_len = len;
  return buf;
}

static void sleep_ms(unsigned ms) {
#if OS_IS == 1
  Sleep(ms);
#else
  struct timespec ts;
  ts.tv_sec = ms / 1000;
  ts.tv_nsec = (long)(ms % 1000) * 1000000L;
  nanosleep(&ts, NULL);
#endif
}

#if OS_IS == 1

static int open_clip(void) {
  for (int i = 0; i < 10; i++) {
    if (OpenClipboard(NULL))
      return 1;
    Sleep(20);
  }
  return 0;
}

char *read_clipboard(void) {
  char *out = NULL;
  if (!IsClipboardFormatAvailable(CF_UNICODETEXT))
    return NULL;
  if (!open_clip())
    return NULL;

  HANDLE hData = GetClipboardData(CF_UNICODETEXT);
  if (hData != NULL) {
    const wchar_t *w = (const wchar_t *)GlobalLock(hData);
    if (w != NULL) {
      int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
      if (n > 0) {
        out = malloc((size_t)n);
        if (out &&
            WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, NULL, NULL) <= 0) {
          free(out);
          out = NULL;
        }
      }
      GlobalUnlock(hData);
    }
  }
  CloseClipboard();
  return out;
}

int write_clipboard(const char *data, size_t len) {
  if (len >= 3 && (unsigned char)data[0] == 0xEF &&
      (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF) {
    data += 3;
    len -= 3;
  }
  if (len > (size_t)INT_MAX)
    return -1;

  UINT cp = CP_UTF8;
  DWORD flags = MB_ERR_INVALID_CHARS;
  int wn = 0;
  if (len > 0) {
    wn = MultiByteToWideChar(cp, flags, data, (int)len, NULL, 0);
    if (wn <= 0) {
      cp = CP_ACP;
      flags = 0;
      wn = MultiByteToWideChar(cp, flags, data, (int)len, NULL, 0);
      if (wn <= 0)
        return -1;
    }
  }

  HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, ((size_t)wn + 1) * sizeof(wchar_t));
  if (!hMem)
    return -1;
  wchar_t *w = (wchar_t *)GlobalLock(hMem);
  if (!w) {
    GlobalFree(hMem);
    return -1;
  }
  if (wn > 0)
    MultiByteToWideChar(cp, flags, data, (int)len, w, wn);
  w[wn] = L'\0';
  GlobalUnlock(hMem);

  if (!open_clip()) {
    GlobalFree(hMem);
    return -1;
  }
  EmptyClipboard();
  if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
    CloseClipboard();
    GlobalFree(hMem);
    return -1;
  }
  CloseClipboard();
  return 0;
}

int clear_clipboard(void) {
  if (!open_clip())
    return -1;
  BOOL ok = EmptyClipboard();
  CloseClipboard();
  return ok ? 0 : -1;
}

#elif defined(__APPLE__)

char *read_clipboard(void) {
  FILE *p = popen("pbpaste 2>/dev/null", "r");
  if (!p)
    return NULL;
  char *buf = read_all(p, NULL);
  pclose(p);
  return buf;
}

int write_clipboard(const char *data, size_t len) {
  FILE *p = popen("pbcopy >/dev/null 2>&1", "w");
  if (!p)
    return -1;
  if (len && fwrite(data, 1, len, p) != len) {
    pclose(p);
    return -1;
  }
  return pclose(p) == 0 ? 0 : -1;
}

int clear_clipboard(void) {
  return system("pbcopy </dev/null >/dev/null 2>&1") == 0 ? 0 : -1;
}

#else

static int x_ignore_error(Display *d, XErrorEvent *e) {
  (void)d;
  (void)e;
  return 0;
}

static Display *x_open(void) {
  static int warned = 0;
  Display *d = XOpenDisplay(NULL);
  if (!d) {
    if (!warned)
      fprintf(stderr, "clipb: can't open the X display (is DISPLAY set?)\n");
    warned = 1;
    return NULL;
  }
  XSetErrorHandler(x_ignore_error);
  return d;
}

static int x_wait(Display *d, int type, XEvent *ev, int ms) {
  int fd = ConnectionNumber(d);
  for (;;) {
    if (XCheckTypedEvent(d, type, ev))
      return 1;
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(fd, &fds);
    struct timeval tv = {ms / 1000, (ms % 1000) * 1000};
    if (select(fd + 1, &fds, NULL, NULL, &tv) <= 0)
      return 0;
  }
}

static char *latin1_to_utf8(const char *s) {
  size_t n = strlen(s), j = 0;
  char *o = malloc(n * 2 + 1);
  if (!o)
    return NULL;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) {
      o[j++] = (char)c;
    } else {
      o[j++] = (char)(0xC0 | (c >> 6));
      o[j++] = (char)(0x80 | (c & 0x3F));
    }
  }
  o[j] = '\0';
  return o;
}

static char *utf8_to_latin1(const char *s, size_t len, size_t *out_len) {
  char *o = malloc(len + 1);
  if (!o)
    return NULL;
  size_t i = 0, j = 0;
  while (i < len) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) {
      o[j++] = (char)c;
      i++;
    } else if ((c & 0xE0) == 0xC0 && i + 1 < len) {
      unsigned cp = ((c & 0x1Fu) << 6) | ((unsigned char)s[i + 1] & 0x3Fu);
      o[j++] = cp < 256 ? (char)cp : '?';
      i += 2;
    } else {
      o[j++] = '?';
      i++;
      while (i < len && ((unsigned char)s[i] & 0xC0) == 0x80)
        i++;
    }
  }
  *out_len = j;
  return o;
}

static char *x_take_property(Display *d, Window w, Atom prop, Atom incr) {
  Atom type;
  int fmt;
  unsigned long n, left;
  unsigned char *data = NULL;

  if (XGetWindowProperty(d, w, prop, 0, ~0L, True, AnyPropertyType, &type, &fmt,
                         &n, &left, &data) != Success)
    return NULL;

  if (type != incr) {
    char *out = NULL;
    if (fmt == 8 && (out = malloc(n + 1)) != NULL) {
      if (n)
        memcpy(out, data, n);
      out[n] = '\0';
    }
    if (data)
      XFree(data);
    return out;
  }

  if (data)
    XFree(data);
  size_t len = 0, cap = 4096;
  char *out = malloc(cap);
  if (!out)
    return NULL;
  for (;;) {
    XEvent ev;
    if (!x_wait(d, PropertyNotify, &ev, 3000)) {
      free(out);
      return NULL;
    }
    if (ev.xproperty.window != w || ev.xproperty.atom != prop ||
        ev.xproperty.state != PropertyNewValue)
      continue;
    data = NULL;
    if (XGetWindowProperty(d, w, prop, 0, ~0L, True, AnyPropertyType, &type,
                           &fmt, &n, &left, &data) != Success)
      break;
    if (n == 0) {
      if (data)
        XFree(data);
      break;
    }
    while (len + n + 1 > cap)
      cap *= 2;
    char *t = realloc(out, cap);
    if (!t) {
      XFree(data);
      free(out);
      return NULL;
    }
    out = t;
    memcpy(out + len, data, n);
    len += n;
    XFree(data);
  }
  out[len] = '\0';
  return out;
}

char *read_clipboard(void) {
  Display *d = x_open();
  if (!d)
    return NULL;

  Atom clip = XInternAtom(d, "CLIPBOARD", False);
  Atom utf8 = XInternAtom(d, "UTF8_STRING", False);
  Atom prop = XInternAtom(d, "CLIPB_DATA", False);
  Atom incr = XInternAtom(d, "INCR", False);
  char *result = NULL;

  if (XGetSelectionOwner(d, clip) != None) {
    Window w =
        XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, 1, 1, 0, 0, 0);
    XSelectInput(d, w, PropertyChangeMask);
    Atom targets[2] = {utf8, XA_STRING};
    for (int t = 0; t < 2 && !result; t++) {
      XConvertSelection(d, clip, targets[t], prop, w, CurrentTime);
      XEvent ev;
      if (!x_wait(d, SelectionNotify, &ev, 3000))
        break;
      if (ev.xselection.property == None)
        continue;
      result = x_take_property(d, w, prop, incr);
      if (result && targets[t] == XA_STRING) {
        char *u = latin1_to_utf8(result);
        free(result);
        result = u;
      }
    }
    XDestroyWindow(d, w);
  }
  XCloseDisplay(d);
  return result;
}

static void x_put(Display *d, Window win, Atom prop, Atom type, const char *buf,
                  size_t len) {
  size_t chunk = (size_t)XMaxRequestSize(d) * 4 - 100;
  if (chunk > 65536)
    chunk = 65536;
  size_t off = 0;
  int mode = PropModeReplace;
  do {
    size_t n = len - off < chunk ? len - off : chunk;
    XChangeProperty(d, win, prop, type, 8, mode,
                    (const unsigned char *)buf + off, (int)n);
    off += n;
    mode = PropModeAppend;
  } while (off < len);
}

static void tell_parent(int fd, char c) {
  ssize_t r = write(fd, &c, 1);
  (void)r;
  close(fd);
}

static void x_serve(const char *data, size_t len, int ready_fd) {
  Display *d = x_open();
  if (!d) {
    tell_parent(ready_fd, 'e');
    _exit(1);
  }
  Window w = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, 1, 1, 0, 0, 0);
  Atom clip = XInternAtom(d, "CLIPBOARD", False);
  Atom utf8 = XInternAtom(d, "UTF8_STRING", False);
  Atom text = XInternAtom(d, "TEXT", False);
  Atom targets = XInternAtom(d, "TARGETS", False);

  XSetSelectionOwner(d, clip, w, CurrentTime);
  XSync(d, False);
  if (XGetSelectionOwner(d, clip) != w) {
    tell_parent(ready_fd, 'e');
    _exit(1);
  }
  tell_parent(ready_fd, 'k');

  for (;;) {
    XEvent ev;
    XNextEvent(d, &ev);
    if (ev.type == SelectionClear)
      break;
    if (ev.type != SelectionRequest)
      continue;

    XSelectionRequestEvent *rq = &ev.xselectionrequest;
    Atom prop = rq->property != None ? rq->property : rq->target;
    XSelectionEvent reply;
    memset(&reply, 0, sizeof reply);
    reply.type = SelectionNotify;
    reply.requestor = rq->requestor;
    reply.selection = rq->selection;
    reply.target = rq->target;
    reply.time = rq->time;
    reply.property = None;

    if (rq->selection == clip) {
      if (rq->target == targets) {
        Atom list[] = {targets, utf8, text, XA_STRING};
        XChangeProperty(d, rq->requestor, prop, XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)list, 4);
        reply.property = prop;
      } else if (rq->target == utf8 || rq->target == text) {
        x_put(d, rq->requestor, prop, utf8, data, len);
        reply.property = prop;
      } else if (rq->target == XA_STRING) {
        size_t ll = 0;
        char *l = utf8_to_latin1(data, len, &ll);
        if (l) {
          x_put(d, rq->requestor, prop, XA_STRING, l, ll);
          free(l);
          reply.property = prop;
        }
      }
    }
    XSendEvent(d, rq->requestor, False, 0, (XEvent *)&reply);
    XFlush(d);
  }
  XCloseDisplay(d);
  _exit(0);
}

int write_clipboard(const char *data, size_t len) {
  int fds[2];
  if (pipe(fds) != 0)
    return -1;
  pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    return -1;
  }
  if (pid == 0) {
    close(fds[0]);
    setsid();
    int nul = open("/dev/null", O_RDWR);
    if (nul >= 0) {
      dup2(nul, 0);
      dup2(nul, 1);
      dup2(nul, 2);
      if (nul > 2)
        close(nul);
    }
    x_serve(data, len, fds[1]);
  }
  close(fds[1]);
  char ok = 0;
  ssize_t r = read(fds[0], &ok, 1);
  close(fds[0]);
  return (r == 1 && ok == 'k') ? 0 : -1;
}

int clear_clipboard(void) {
  Display *d = x_open();
  if (!d)
    return -1;
  XSetSelectionOwner(d, XInternAtom(d, "CLIPBOARD", False), None, CurrentTime);
  XSync(d, False);
  XCloseDisplay(d);
  return 0;
}

#endif

typedef struct {
  long long ts;
  size_t len;
  char *data;
} Entry;

static char *history_path(void) {
  char *p = NULL;
  size_t n;
#if OS_IS == 1
  const char *base = getenv("LOCALAPPDATA");
  if (!base || !*base)
    base = getenv("TEMP");
  if (!base || !*base)
    return NULL;
  n = strlen(base) + 32;
  p = malloc(n);
  if (p)
    snprintf(p, n, "%s\\clipb\\history.dat", base);
#else
  const char *xdg = getenv("XDG_DATA_HOME");
  const char *home = getenv("HOME");
  if (xdg && *xdg) {
    n = strlen(xdg) + 32;
    p = malloc(n);
    if (p)
      snprintf(p, n, "%s/clipb/history.dat", xdg);
  } else if (home && *home) {
    n = strlen(home) + 48;
    p = malloc(n);
    if (p)
      snprintf(p, n, "%s/.local/share/clipb/history.dat", home);
  }
#endif
  return p;
}

static void make_dirs(const char *path) {
  char *tmp = malloc(strlen(path) + 1);
  if (!tmp)
    return;
  strcpy(tmp, path);
  for (char *s = tmp + 1; *s; s++) {
    if (*s == '/' || *s == '\\') {
      char c = *s;
      *s = '\0';
#if OS_IS == 1
      CreateDirectoryA(tmp, NULL);
#else
      mkdir(tmp, 0700);
#endif
      *s = c;
    }
  }
  free(tmp);
}

static void entries_free(Entry *e, size_t n) {
  for (size_t i = 0; i < n; i++)
    free(e[i].data);
  free(e);
}

static Entry *history_load(size_t *count) {
  *count = 0;
  char *path = history_path();
  if (!path)
    return NULL;
  FILE *f = fopen(path, "rb");
  free(path);
  if (!f)
    return NULL;

  Entry *v = NULL;
  size_t n = 0, cap = 0;
  char line[96];
  while (fgets(line, sizeof line, f)) {
    char *end = NULL;
    long long ts = strtoll(line, &end, 10);
    unsigned long long len = strtoull(end, NULL, 10);
    if (len > ENTRY_SANITY_LIMIT)
      break;
    char *data = malloc((size_t)len + 1);
    if (!data)
      break;
    if (fread(data, 1, (size_t)len, f) != (size_t)len) {
      free(data);
      break;
    }
    data[len] = '\0';
    fgetc(f);
    if (n == cap) {
      cap = cap ? cap * 2 : 16;
      Entry *t = realloc(v, cap * sizeof *v);
      if (!t) {
        free(data);
        break;
      }
      v = t;
    }
    v[n].ts = ts;
    v[n].len = (size_t)len;
    v[n].data = data;
    n++;
  }
  fclose(f);
  *count = n;
  return v;
}

static int history_save(const Entry *v, size_t n) {
  char *path = history_path();
  if (!path)
    return -1;
  make_dirs(path);
  FILE *f = fopen(path, "wb");
  free(path);
  if (!f)
    return -1;
  for (size_t i = 0; i < n; i++) {
    fprintf(f, "%lld %zu\n", v[i].ts, v[i].len);
    fwrite(v[i].data, 1, v[i].len, f);
    fputc('\n', f);
  }
  fclose(f);
  return 0;
}

static void history_add(const char *data, size_t len) {
  if (len == 0)
    return;
  size_t n = 0;
  Entry *v = history_load(&n);

  if (n > 0 && v[n - 1].len == len && memcmp(v[n - 1].data, data, len) == 0) {
    entries_free(v, n);
    return;
  }

  Entry *t = realloc(v, (n + 1) * sizeof *v);
  if (!t) {
    entries_free(v, n);
    return;
  }
  v = t;
  v[n].data = malloc(len + 1);
  if (!v[n].data) {
    entries_free(v, n);
    return;
  }
  memcpy(v[n].data, data, len);
  v[n].data[len] = '\0';
  v[n].len = len;
  v[n].ts = (long long)time(NULL);
  n++;

  if (n > HISTORY_MAX) {
    size_t drop = n - HISTORY_MAX;
    for (size_t i = 0; i < drop; i++)
      free(v[i].data);
    memmove(v, v + drop, (n - drop) * sizeof *v);
    n -= drop;
  }
  history_save(v, n);
  entries_free(v, n);
}

static int fail_empty(void) {
  fprintf(stderr, "clipb: clipboard is empty or does not contain text\n");
  return 1;
}

static int cmd_read(void) {
  char *s = read_clipboard();
  if (!s)
    return fail_empty();
  size_t n = strlen(s);
  fwrite(s, 1, n, stdout);
  history_add(s, n);
  free(s);
  return 0;
}

static int cmd_write(void) {
  if (IS_TTY(stdin)) {
#if OS_IS == 1
    fprintf(stderr, "clipb: reading stdin, finish with Ctrl+Z then Enter\n");
#else
    fprintf(stderr, "clipb: reading stdin, finish with Ctrl+D\n");
#endif
  }
  size_t n = 0;
  char *s = read_all(stdin, &n);
  if (!s) {
    fprintf(stderr, "clipb: out of memory\n");
    return 1;
  }
  int rc = write_clipboard(s, n);
  if (rc != 0)
    fprintf(stderr, "clipb: failed to write to the clipboard\n");
  else
    history_add(s, n);
  free(s);
  return rc == 0 ? 0 : 1;
}

static int cmd_clear(void) {
  if (clear_clipboard() != 0) {
    fprintf(stderr, "clipb: failed to clear the clipboard\n");
    return 1;
  }
  return 0;
}

static int cmd_get_history(void) {
  size_t n = 0;
  Entry *v = history_load(&n);
  if (n == 0) {
    fprintf(stderr, "clipb: history is empty "
                    "(it fills as you use r / w or run 'clipb watch')\n");
    entries_free(v, n);
    return 0;
  }
  for (size_t i = n; i > 0; i--) {
    const Entry *e = &v[i - 1];
    char stamp[32] = "";
    time_t t = (time_t)e->ts;
    struct tm *tmv = localtime(&t);
    if (tmv)
      strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", tmv);
    printf("[%zu] %s\n", n - i + 1, stamp);
    fwrite(e->data, 1, e->len, stdout);
    if (e->len == 0 || e->data[e->len - 1] != '\n')
      fputc('\n', stdout);
    fputc('\n', stdout);
  }
  entries_free(v, n);
  return 0;
}

static int cmd_reset_history(void) {
  char *path = history_path();
  if (!path) {
    fprintf(stderr, "clipb: cannot locate history file\n");
    return 1;
  }
  int rc = remove(path);
  free(path);
  if (rc != 0 && errno != ENOENT) {
    fprintf(stderr, "clipb: could not remove history\n");
    return 1;
  }
  fprintf(stderr, "clipb: history cleared\n");
  return 0;
}

static int cmd_copy_text(const char *text) {
  if (write_clipboard(text, strlen(text)) != 0) {
    fprintf(stderr, "clipb: failed to write to the clipboard\n");
    return 1;
  }
  return 0;
}

static int cmd_to_binary(void) {
  char *s = read_clipboard();
  if (!s)
    return fail_empty();
  size_t n = strlen(s);
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    for (int b = 7; b >= 0; b--)
      putchar('0' + ((c >> b) & 1));
    putchar(i + 1 < n ? ' ' : '\n');
  }
  if (n == 0)
    putchar('\n');
  free(s);
  return 0;
}

static int cmd_to_hex(void) {
  char *s = read_clipboard();
  if (!s)
    return fail_empty();
  size_t n = strlen(s);
  for (size_t i = 0; i < n; i++) {
    printf("0x%02X", (unsigned char)s[i]);
    putchar(i + 1 < n ? ' ' : '\n');
  }
  if (n == 0)
    putchar('\n');
  free(s);
  return 0;
}

static int cmd_to_unicode(void) {
  char *s = read_clipboard();
  if (!s)
    return fail_empty();
#if OS_IS == 1
  HANDLE ho = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD mode;
  if (GetConsoleMode(ho, &mode)) {
    int wn = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = wn > 0 ? malloc((size_t)wn * sizeof *w) : NULL;
    if (w && MultiByteToWideChar(CP_UTF8, 0, s, -1, w, wn) > 0) {
      DWORD written;
      WriteConsoleW(ho, w, (DWORD)(wn - 1), &written, NULL);
    }
    free(w);
    free(s);
    return 0;
  }
#endif
  fwrite(s, 1, strlen(s), stdout);
  free(s);
  return 0;
}

static int cmd_watch(void) {
  char *last = NULL;
#if OS_IS == 1
  DWORD seq = 0;
  int first = 1;
#endif
  fprintf(stderr, "clipb: watching clipboard, press Ctrl+C to stop\n");
  for (;;) {
#if OS_IS == 1
    DWORD now = GetClipboardSequenceNumber();
    if (!first && now == seq) {
      sleep_ms(300);
      continue;
    }
    first = 0;
    seq = now;
#endif
    char *cur = read_clipboard();
    if (cur && *cur && (!last || strcmp(last, cur) != 0)) {
      history_add(cur, strlen(cur));
      free(last);
      last = cur;
    } else {
      free(cur);
    }
    sleep_ms(500);
  }
  return 0;
}

int main(int argc, char **argv) {
#if OS_IS == 1
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
#endif

  if (argc < 2) {
    fputs(HELP_TEXT, stderr);
    return 2;
  }
  const char *a = argv[1];

  if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
    fputs(HELP_TEXT, stdout);
    return 0;
  }
  if (!strcmp(a, "-v") || !strcmp(a, "--version")) {
    fputs(VERSION_TEXT, stdout);
    return 0;
  }

  if (!strcmp(a, "r"))
    return cmd_read();
  if (!strcmp(a, "w"))
    return cmd_write();
  if (!strcmp(a, "c"))
    return cmd_clear();
  if (!strcmp(a, "gh"))
    return cmd_get_history();
  if (!strcmp(a, "rh"))
    return cmd_reset_history();
  if (!strcmp(a, "csh"))
    return cmd_copy_text(HELP_TEXT);
  if (!strcmp(a, "csv"))
    return cmd_copy_text(VERSION_TEXT);
  if (!strcmp(a, "ctb"))
    return cmd_to_binary();
  if (!strcmp(a, "cth"))
    return cmd_to_hex();
  if (!strcmp(a, "ctu"))
    return cmd_to_unicode();
  if (!strcmp(a, "watch"))
    return cmd_watch();

  fprintf(stderr, "clipb: unknown command '%s'\n\n", a);
  fputs(HELP_TEXT, stderr);
  return 2;
}
