/* Check direct branches from the RP time-critical entry points.  Symbol
 * addresses, not demangled names, identify nodes in the call graph. */
#include "jh_host_tools.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

typedef struct {
  uint64_t start, size;
  const char *name, *plain;
  size_t sequence;
  bool seen;
} symbol_t;

typedef struct {
  jh_cli_t *ctx;
  const char *elf, *objdump, *atomics;
  jb_vector_t symbols, pending;
  pcre2_code *branch;
  pcre2_match_data *match;
  bool failed;
} image_t;

static bool in_ram(uint64_t address) {
  return address >= 0x20000000 && address < 0x20082000;
}

static const char *plain_name(jh_cli_t *ctx, const char *name) {
  size_t n = strlen(name);
  if (n >= 6 && !strcmp(name + n - 6, " const"))
    n -= 6;
  if (n && name[n - 1] == ')') {
    size_t depth = 1;
    for (size_t i = n - 1; i; --i) {
      if (name[i - 1] == ')')
        ++depth;
      if (name[i - 1] == '(' && !--depth) {
        n = i - 1;
        break;
      }
    }
  }
  return !name[n] ? name
                  : jh_cli_text(ctx, JH_PARTS(((jb_json_span_t){name, n})));
}

static int order(const void *a, const void *b) {
  const symbol_t *x = a, *y = b;
  if (x->start != y->start)
    return x->start < y->start ? -1 : 1;
  if (x->size != y->size)
    return x->size < y->size ? -1 : 1;
  return strcmp(x->name, y->name);
}

static bool symbols(image_t *im, const char *nm, bool demangle,
                    jb_vector_t *out) {
  const char *args[] = {"-S", demangle ? "-C" : im->elf,
                        demangle ? im->elf : NULL, NULL};
  uint32_t code = 1;
  const char *text =
      jh_host_output(im->ctx, nm, im->ctx->base, args, 30000, &code);
  if (!jh_cli_require(im->ctx, code ? HAL_EIO : HAL_OK, 1, "nm failed") ||
      !jh_cli_ok(im->ctx,
                 jb_vector_init(out, sizeof(symbol_t), jb_heap_allocator())))
    return false;
  const char *space = " \t";
  for (const char *p = text; *p;) {
    const char *end = p + strcspn(p, "\r\n");
    const char *line = p + strspn(p, space);
    p = end + strspn(end, "\r\n");
    if (line >= end)
      continue;
    /* Undefined and unsized symbols have fewer than four fields. Once
     * nm gives a full record, dropping an invalid range could hide a call
     * into flash. The name may itself contain spaces after demangling. */
    const char *fields[3], *stops[3];
    for (size_t i = 0; i < COUNTOF(fields); ++i) {
      fields[i] = line;
      stops[i] = line + strcspn(line, " \t\r\n");
      line = stops[i] + strspn(stops[i], space);
    }
    if (line >= end)
      continue;
    char *address_end, *size_end;
    const uint64_t start = strtoull(fields[0], &address_end, 16);
    const uint64_t size = strtoull(fields[1], &size_end, 16);
    bool valid = address_end == stops[0] && size_end == stops[1] &&
                 start <= UINT32_MAX && size <= UINT32_MAX;
    if (!jh_cli_require(im->ctx, valid ? HAL_OK : HAL_ECONFIG, 1,
                        "invalid RP symbol range"))
      return false;
    const jb_json_span_t raw = {line, (size_t)(end - line)};
    const char *name = jh_cli_text(im->ctx, JH_PARTS(raw));
    symbol_t item = {.start = start,
                     .size = size,
                     .name = name,
                     .sequence = jb_vector_size(out)};
    if (!jh_cli_ok(im->ctx, jb_vector_append(out, &item, 1)))
      return false;
  }
  if (jb_vector_size(out) > 1)
    qsort(jb_vector_data(out), jb_vector_size(out), sizeof(symbol_t), order);
  return true;
}

/* Return the first symbol at the given address or the insertion point. */
static size_t first(jb_vector_t *list, uint64_t address) {
  size_t a = 0, b = jb_vector_size(list);
  while (a < b) {
    const size_t middle = a + (b - a) / 2;
    const symbol_t *item = jb_vector_at(list, middle);
    if (item->start < address)
      a = middle + 1;
    else
      b = middle;
  }
  return a;
}

static bool load(image_t *im, const char *nm) {
  jb_vector_t display = {0};
  bool ok =
      symbols(im, nm, true, &display) && symbols(im, nm, false, &im->symbols);
  for (size_t i = 0; ok && i < jb_vector_size(&im->symbols); ++i) {
    symbol_t *s = jb_vector_at(&im->symbols, i);
    const char *name = s->name;
    size_t seq = SIZE_MAX;
    for (size_t j = first(&display, s->start); j < jb_vector_size(&display);
         ++j) {
      const symbol_t *shown = jb_vector_at(&display, j);
      if (shown->start != s->start)
        break;
      if (shown->size == s->size && shown->sequence < seq) {
        name = shown->name;
        seq = shown->sequence;
      }
    }
    s->plain = plain_name(im->ctx, name);
    ok = im->ctx->failure.status == HAL_OK;
  }
  jb_vector_destroy(&display);
  return ok;
}

static symbol_t *containing(image_t *im, uint64_t address) {
  for (size_t i = first(&im->symbols, address + 1); i > 0; --i) {
    symbol_t *s = jb_vector_at(&im->symbols, i - 1);
    if (s->size)
      return address - s->start < s->size ? s : NULL;
  }
  return NULL;
}

static bool allowed(const image_t *im, const char *root, const char *name) {
  if (!strcmp(root, "hal_gpio_write") &&
      (!strcmp(name, "hal_assert_fail") ||
       !strcmp(name, "hal_cyw43_digitalWrite") ||
       !strcmp(name, "cyw43_gpio_write")))
    return true;
  if (!strcmp(im->atomics, "none") || strncmp(name, "__atomic_", 9))
    return false;
  const char *token = name + 9;
  size_t n = strspn(
      token, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
  return n && !token[n] &&
         (!strcmp(im->atomics, "all") ||
          (n > 2 && !strcmp(token + n - 2, "_8")));
}

static void enqueue(image_t *im, symbol_t *s) {
  symbol_t *same = jb_vector_at(&im->symbols, first(&im->symbols, s->start));
  if (!same->seen) {
    same->seen = true;
    (void)jh_cli_ok(im->ctx, jb_vector_append(&im->pending, &s, 1));
  }
}

static void follow(image_t *im, const char *root, const char *where,
                   uint64_t address) {
  symbol_t *s = containing(im, address);
  if (!s) {
    fprintf(stderr,
            "[JH-RP-RAM] %s: branches to 0x%08" PRIx64 ", no known function\n",
            where, address);
    im->failed = true;
    return;
  }
  const size_t n = strlen(s->name);
  if (n > 9 && !strncmp(s->name, "__", 2) &&
      !strcmp(s->name + n - 7, "_veneer")) {
    symbol_t *via = NULL;
    for (size_t i = 0; i < jb_vector_size(&im->symbols); ++i) {
      symbol_t *item = jb_vector_at(&im->symbols, i);
      if (strlen(item->name) == n - 9 &&
          !memcmp(s->name + 2, item->name, n - 9) &&
          (!via || item->sequence < via->sequence))
        via = item;
    }
    if (!via) {
      fprintf(stderr,
              "[JH-RP-RAM] %s: calls %s, a veneer to an unknown symbol\n",
              where, s->name);
      im->failed = true;
      return;
    }
    s = via;
  }
  if (in_ram(s->start))
    enqueue(im, s);
  else if (!allowed(im, root, s->plain)) {
    fprintf(stderr, "[JH-RP-RAM] %s: calls %s at 0x%08" PRIx64 " in flash\n",
            where, s->plain, s->start);
    im->failed = true;
  }
}

static void inspect(image_t *im, const char *root, symbol_t *s) {
  char start[48], stop[48];
  (void)snprintf(start, sizeof start, "--start-address=0x%" PRIx64, s->start);
  (void)snprintf(stop, sizeof stop, "--stop-address=0x%" PRIx64,
                 s->start + s->size);
  const char *args[] = {"-d", "--no-show-raw-insn", "-C", start, stop, im->elf,
                        NULL};
  uint32_t code = 1;
  const char *listing =
      jh_host_output(im->ctx, im->objdump, im->ctx->base, args, 30000, &code);
  if (!jh_cli_require(im->ctx, code ? HAL_EIO : HAL_OK, 1, "objdump failed"))
    return;
  const char *where =
      !strcmp(root, s->plain)
          ? root
          : jh_cli_text(im->ctx, JH_PARTS(jh_span(root), jh_span(" -> "),
                                          jh_span(s->plain)));
  for (const char *p = listing; *p && im->ctx->failure.status == HAL_OK;) {
    const size_t n = strcspn(p, "\n");
    const int rc =
        pcre2_match(im->branch, (PCRE2_SPTR)p, n, 0, 0, im->match, NULL);
    if (rc > 0) {
      PCRE2_SIZE *v = pcre2_get_ovector_pointer(im->match);
      const uint64_t address = strtoull(p + v[rc == 2 ? 2 : 4], NULL, 16);
      if (!jh_cli_require(im->ctx, address <= UINT32_MAX ? HAL_OK : HAL_ECONFIG,
                          1, "invalid RP branch target"))
        return;
      if (address < s->start || address >= s->start + s->size)
        follow(im, root, where, address);
    } else if (rc != PCRE2_ERROR_NOMATCH) {
      (void)jh_cli_require(im->ctx, HAL_EIO, 1, "cannot parse disassembly");
      return;
    }
    p += n;
    if (*p)
      ++p;
  }
}

static void scan(image_t *im) {
  static const char *const roots[] = {"hal_micros",
                                      "hal_gpio_write",
                                      "hal_micros64",
                                      "timer_dispatch_callback",
                                      "timer_internal_alarm_cb",
                                      "timer_internal_alarm_cb_body",
                                      "timer_alarm_owned"};
  for (size_t k = 0; k < COUNTOF(roots) && im->ctx->failure.status == HAL_OK;
       ++k) {
    bool found = false;
    const char *root = roots[k];
    for (size_t i = 0;
         i < jb_vector_size(&im->symbols) && im->ctx->failure.status == HAL_OK;
         ++i) {
      symbol_t *s = jb_vector_at(&im->symbols, i);
      if (strcmp(s->plain, root))
        continue;
      found = true;
      if (!in_ram(s->start)) {
        fprintf(stderr, "[JH-RP-RAM] %s: at 0x%08" PRIx64 ", not in SRAM\n",
                root, s->start);
        im->failed = true;
        continue;
      }
      for (size_t j = 0; j < jb_vector_size(&im->symbols); ++j)
        ((symbol_t *)jb_vector_at(&im->symbols, j))->seen = false;
      enqueue(im, s);
      while (jb_vector_size(&im->pending) &&
             im->ctx->failure.status == HAL_OK) {
        const size_t top = jb_vector_size(&im->pending) - 1;
        symbol_t *node = *(symbol_t **)jb_vector_at(&im->pending, top);
        if (!jh_cli_ok(im->ctx, jb_vector_erase(&im->pending, top, 1)))
          break;
        inspect(im, root, node);
      }
    }
    if (!found && k < 2) {
      fprintf(stderr, "[JH-RP-RAM] %s: missing from the image\n", root);
      im->failed = true;
    }
  }
}

int jh_cli_ram(jh_cli_t *ctx) {
  if (!jh_cli_value(ctx, opt_file, "ram check requires --file") ||
      !jh_cli_value(ctx, opt_nm, "ram check requires --nm") ||
      !jh_cli_value(ctx, opt_objdump, "ram check requires --objdump"))
    return 0;
  const char *policy = ctx->args.present[opt_atomic_helpers]
                           ? ctx->args.values[opt_atomic_helpers]
                           : "none";
  if (!jh_cli_require(
          ctx,
          (!ctx->json && (!strcmp(policy, "all") || !strcmp(policy, "none") ||
                          !strcmp(policy, "wide")))
              ? HAL_OK
              : HAL_EINVAL,
          2, "use --atomic-helpers none, wide or all without --json"))
    return 0;
  const char *nm = jh_host_program(ctx, ctx->args.values[opt_nm]);
  image_t im = {.ctx = ctx,
                .elf = ctx->args.values[opt_file],
                .atomics = policy,
                .objdump = jh_host_program(ctx, ctx->args.values[opt_objdump])};
  if (!jh_cli_require(ctx, nm && im.objdump ? HAL_OK : HAL_ENOENT, 1,
                      "cannot locate nm or objdump"))
    return 0;
  /* Disassembler comments (e.g. jalr on RV32) take priority over direct
   * targets. Indirect calls without a resolved address are not followed. */
  static const char instruction[] =
      "^\\s*[0-9a-f]+:\\s+(?:(?:(?:blx?|b)(?:eq|ne|cs|hs|cc|lo|mi|pl|vs|vc|hi|"
      "ls|ge|lt|gt|le|al)?|cbn?z)(?:\\.[wn])?"
      "|(?:c\\.)?(?:j|jal|jalr|call|tail|beqz?|bnez?|bltu?|bgeu?|bgtu?|bleu?|"
      "bltz|bgez|blez|bgtz))"
      "(?![\\w.])(?:.*?#\\s*([0-9a-f]+)\\s+<|.*?\\b([0-9a-f]+)\\s+<)";
  int error = 0;
  PCRE2_SIZE offset = 0;
  im.branch = pcre2_compile((PCRE2_SPTR)instruction, PCRE2_ZERO_TERMINATED, 0,
                            &error, &offset, NULL);
  if (im.branch)
    im.match = pcre2_match_data_create_from_pattern(im.branch, NULL);
  if (jh_cli_require(ctx, im.match ? HAL_OK : HAL_ENOMEM, 1,
                     "cannot allocate instruction matcher") &&
      jh_cli_ok(ctx, jb_vector_init(&im.pending, sizeof(symbol_t *),
                                    jb_heap_allocator())) &&
      load(&im, nm))
    scan(&im);
  pcre2_match_data_free(im.match);
  pcre2_code_free(im.branch);
  jb_vector_destroy(&im.symbols);
  jb_vector_destroy(&im.pending);
  if (!im.failed && ctx->failure.status == HAL_OK)
    printf("RP RAM paths: %s PASS\n", im.elf);
  return im.failed ? 1 : 0;
}
