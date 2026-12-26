/* tests/hardware/lora_sx1262, command router: the LINK variants of example 27
 * send a 500-byte echo command over a reliable LoRa link. The initiator
 * prints a REQUEST and a RESPONSE record of each transaction, the responder
 * a HANDLE record, all with the request id; both print READY with their
 * addresses and session every 5 seconds. */
#include "jh_failure.h"
#include "jh_python_repr.h"
#include "jh_verify.h"
#include <inttypes.h>
#include <jb/map.h>
#include <stdarg.h>
#include <stdio.h>

#define PAYLOAD_LENGTH 500
#define FRAGMENT_COUNT 3
#define MINIMUM_TRANSACTIONS 3u

static const uint64_t addresses[JH_VERIFY_ROLES] = {0x1001u, 0x1002u};

static const char fault_pattern[] = "(?s).*?(JHCMD1 (?:ERROR|TIMEOUT)\\b.*)";

enum {
  ID,
  LENGTH,
  FRAGMENTS,
  CALL,
  MATCH,
  RSSI,
  SNR,
  CRC, /* The first hexadecimal field. */
  PEER,
  ADDRESS,
  SESSION,
  SECURITY,
  STATUS, /* The first text field. */
  SOURCE,
  ROLE,
  FIELDS
};

typedef struct {
  jb_json_span_t texts[FIELDS];
  int64_t numbers[CRC];
  uint64_t words[STATUS];
} record_t;

enum { REQUEST, HANDLER, RESPONSE, KINDS };
#define RECORD_FIELDS 12u

/* The name of each number before its digits in a problem. */
static const char *const number_names[STATUS] = {
    "id ",  "len ", "fragments ", "call ",      "match ",     "rssi ",
    "snr ", "crc ", "peer 0x",    "address 0x", "session 0x", "security 0x"};

/* One kind of record: group 1 of the pattern is the whole record and the
 * next groups are its fields. The patterns take any number, so one that the
 * firmware cannot print is found out of range and not passed over. */
typedef struct {
  const char *name;
  jh_verify_role_t role;
  const char *marker, *pattern;
  size_t count;
  unsigned char fields[RECORD_FIELDS];
} kind_t;

#define NUMBER "(-?\\d+)"
#define HEX(digits) "([0-9A-Fa-f]{" digits ",})"
#define HEAD "id=" NUMBER " len=" NUMBER " crc=" HEX("8") " fragments=" NUMBER
#define LINK "security=0x" HEX("8") " rssi=" NUMBER " snr=" NUMBER
static const kind_t kinds[KINDS] = {
    {"request",
     JH_VERIFY_INITIATOR,
     "JHCMD1 REQUEST ",
     "(?s).*?(JHCMD1 REQUEST " HEAD ").*",
     4,
     {ID, LENGTH, CRC, FRAGMENTS}},
    {"handler",
     JH_VERIFY_RESPONDER,
     "JHCMD1 HANDLE ",
     "(?s).*?(JHCMD1 HANDLE " HEAD " status=(HAL_[A-Z0-9_]+) call=" NUMBER
     " source=([A-Z0-9_]+) peer=0x" HEX("4") " session=0x" HEX("1") " " LINK
                                                                    ").*",
     12,
     {ID, LENGTH, CRC, FRAGMENTS, STATUS, CALL, SOURCE, PEER, SESSION, SECURITY,
      RSSI, SNR}},
    {"response",
     JH_VERIFY_INITIATOR,
     "JHCMD1 RESPONSE ",
     "(?s).*?(JHCMD1 RESPONSE " HEAD " status=(HAL_[A-Z0-9_]+) match=" NUMBER
     " source=0x" HEX("4") " session=0x" HEX("1") " " LINK ").*",
     11,
     {ID, LENGTH, CRC, FRAGMENTS, STATUS, MATCH, ADDRESS, SESSION, SECURITY,
      RSSI, SNR}},
};
/* Both devices print it, each with its own role. */
static const kind_t ready_kind = {
    .name = "READY",
    .pattern = "(?s).*?(JHCMD1 READY role=(initiator|responder) local=0x" HEX(
        "4") " peer=0x" HEX("4") " payload=" NUMBER
                                 " sources=LORA_LINK\\|BLE_STREAM "
                                 "session=0x" HEX("1") ").*",
    .count = 5,
    .fields = {ROLE, ADDRESS, PEER, LENGTH, SESSION}};
#undef NUMBER
#undef HEX
#undef HEAD
#undef LINK

/* The records of one request id as their devices printed them, empty while
 * absent. */
typedef struct {
  jb_string_t records[KINDS];
} transaction_t;

typedef struct {
  jb_map_t transactions; /* int64_t request id to transaction_t. */
  jb_vector_t calls;     /* int64_t call numbers of the handler, in order. */
  jb_vector_t problems, faults; /* Texts, each once. */
  bool reported;                /* Some JHCMD1 line came. */
  bool ready[JH_VERIFY_ROLES];  /* A valid READY record came. */
  uint64_t sessions[JH_VERIFY_ROLES];
} link_t;

/* Keep a problem of a record; texts of fixed words and numbers only. */
static void note(link_t *link, hal_status_t *status, const char *format, ...) {
  char text[160];
  va_list arguments;
  va_start(arguments, format);
  (void)vsnprintf(text, sizeof text, format, arguments);
  va_end(arguments);
  if (*status == HAL_OK)
    *status = jh_list_push_once(&link->problems, jh_span(text));
}

static uint64_t hexadecimal(jb_json_span_t text) {
  bool negative = false;
  uint64_t value = 0;
  (void)jh_python_int(text, 16, UINT64_MAX, &negative, &value);
  return value;
}

static hal_status_t take_fault(link_t *link, jh_verify_role_t role,
                               jb_json_span_t line, bool *matched) {
  jb_json_span_t fault = {0};
  hal_status_t status =
      jh_verify_fullmatch(fault_pattern, line, &fault, 1, matched);
  if (status != HAL_OK || !*matched)
    return status;
  jb_string_t text = {0};
  status = jb_string_init(&text, jb_heap_allocator());
  jh_put(&text, &status, jh_verify_role_name(role));
  jh_put(&text, &status, ": ");
  jh_put_span(&text, &status, fault);
  if (status == HAL_OK)
    status = jh_list_push_once(&link->faults, jh_string_span(&text));
  jb_string_destroy(&text);
  return status;
}

/* The record of kind in text; whole receives its bytes. Numbers saturate far
 * past the range of the firmware. */
static hal_status_t parse(const kind_t *kind, jb_json_span_t text,
                          jb_json_span_t *whole, record_t *record,
                          bool *matched) {
  jb_json_span_t groups[RECORD_FIELDS + 1u];
  const hal_status_t status = jh_verify_fullmatch(kind->pattern, text, groups,
                                                  kind->count + 1u, matched);
  if (status != HAL_OK || !*matched)
    return status;
  *whole = groups[0];
  for (size_t i = 0; i < kind->count && *matched; ++i) {
    const size_t field = kind->fields[i];
    record->texts[field] = groups[i + 1u];
    if (field < CRC)
      *matched = jh_verify_int(groups[i + 1u], &record->numbers[field]);
    else if (field < STATUS)
      record->words[field] = hexadecimal(groups[i + 1u]);
  }
  return HAL_OK;
}

/* RSSI and SNR are printed as int, the other numbers from 32 unsigned bits. */
static bool in_range(const record_t *record, size_t field) {
  if (field >= CRC)
    return record->words[field] <= UINT32_MAX;
  const int64_t number = record->numbers[field];
  return field == RSSI || field == SNR
             ? number >= INT32_MIN && number <= INT32_MAX
             : number >= 0 && number <= UINT32_MAX;
}

/* False with a problem for a damaged record. It must not be judged further:
 * saturated ids would match each other. */
static bool intact(link_t *link, jh_verify_role_t role, const kind_t *kind,
                   const record_t *record, hal_status_t *status) {
  for (size_t i = 0; i < kind->count; ++i) {
    const size_t field = kind->fields[i];
    if (field >= STATUS || in_range(record, field))
      continue;
    jh_verify_out_of_range(&link->problems, status, role, kind->name,
                           number_names[field], record->texts[field]);
    return false;
  }
  return true;
}

static bool addressed_as(const record_t *ready, jh_verify_role_t role) {
  return ready->words[ADDRESS] == addresses[role] &&
         ready->words[PEER] == addresses[(role + 1) % JH_VERIFY_ROLES];
}

/* A READY record: the addresses of its role, the payload of the example and
 * a session that stays the same. */
static hal_status_t take_ready(link_t *link, jh_verify_role_t role,
                               jb_json_span_t line, bool *matched) {
  jb_json_span_t whole = {0};
  record_t ready = {0};
  hal_status_t status = parse(&ready_kind, line, &whole, &ready, matched);
  if (status != HAL_OK || !*matched ||
      !intact(link, role, &ready_kind, &ready, &status))
    return status;
  const jh_verify_role_t declared = ready.texts[ROLE].data[0] == 'i'
                                        ? JH_VERIFY_INITIATOR
                                        : JH_VERIFY_RESPONDER;
  const char *name = jh_verify_role_name(declared);
  const uint64_t session = ready.words[SESSION];
  const bool addressed = addressed_as(&ready, declared);
  const bool changed =
      link->ready[declared] && link->sessions[declared] != session;
  if (declared != role)
    note(link, &status, "%s stream declares READY role %s",
         jh_verify_role_name(role), name);
  if (!addressed)
    note(link, &status, "%s READY addresses are 0x%04" PRIX64 "->0x%04" PRIX64,
         name, ready.words[ADDRESS], ready.words[PEER]);
  if (ready.numbers[LENGTH] != PAYLOAD_LENGTH)
    note(link, &status, "%s READY payload is %" PRId64 ", expected %d", name,
         ready.numbers[LENGTH], PAYLOAD_LENGTH);
  if (session == 0)
    note(link, &status, "%s READY session is zero", name);
  if (changed)
    note(link, &status, "%s READY session changed", name);
  if (declared == role && addressed &&
      ready.numbers[LENGTH] == PAYLOAD_LENGTH && session != 0 && !changed) {
    link->ready[declared] = true;
    link->sessions[declared] = session;
  }
  return status;
}

static hal_status_t transaction_of(link_t *link, int64_t id,
                                   transaction_t **transaction) {
  void *found = NULL;
  hal_status_t status = jb_map_find(&link->transactions, &id, &found);
  if (status == HAL_ENOENT) {
    transaction_t added = {0};
    status = HAL_OK;
    for (size_t i = 0; i < KINDS && status == HAL_OK; ++i)
      status = jb_string_init(&added.records[i], jb_heap_allocator());
    if (status == HAL_OK)
      status = jb_map_insert(&link->transactions, &id, &added);
    if (status == HAL_OK)
      status = jb_map_find(&link->transactions, &id, &found);
  }
  *transaction = found;
  return status;
}

static hal_status_t take_record(link_t *link, size_t index, jb_json_span_t line,
                                bool *matched) {
  const kind_t *kind = &kinds[index];
  jb_json_span_t whole = {0};
  record_t record = {0};
  hal_status_t status = parse(kind, line, &whole, &record, matched);
  if (status != HAL_OK || !*matched ||
      !intact(link, kind->role, kind, &record, &status))
    return status;
  if (index == HANDLER)
    status = jb_vector_append(&link->calls, &record.numbers[CALL], 1);
  transaction_t *transaction = NULL;
  if (status == HAL_OK)
    status = transaction_of(link, record.numbers[ID], &transaction);
  if (status != HAL_OK)
    return status;
  jb_string_t *kept = &transaction->records[index];
  if (jb_string_size(kept) == 0)
    return jb_string_assign(kept, whole.data, whole.length);
  note(link, &status, "%s %s record for id %" PRId64,
       jh_span_equal(jh_string_span(kept), whole) ? "duplicate" : "conflicting",
       kind->name, record.numbers[ID]);
  return status;
}

static hal_status_t take(void *context, jh_verify_role_t role,
                         jb_json_span_t line) {
  link_t *link = context;
  if (!jh_verify_search(line, "JHCMD1 ", NULL))
    return HAL_OK;
  link->reported = true;
  bool matched = false;
  hal_status_t status = take_fault(link, role, line, &matched);
  if (status == HAL_OK && !matched)
    status = take_ready(link, role, line, &matched);
  for (size_t i = 0; i < KINDS && status == HAL_OK && !matched; ++i)
    if (kinds[i].role == role && jh_verify_search(line, kinds[i].marker, NULL))
      status = take_record(link, i, line, &matched);
  return status;
}

/* "<request id>: " and why its transaction is not valid, separated by "; ". */
typedef struct {
  jb_string_t text;
  hal_status_t status;
  size_t count;
} reasons_t;

static void reason(reasons_t *reasons, const char *format, ...) {
  char text[200];
  va_list arguments;
  va_start(arguments, format);
  (void)vsnprintf(text, sizeof text, format, arguments);
  va_end(arguments);
  if (reasons->count++ != 0)
    jh_put(&reasons->text, &reasons->status, "; ");
  jh_put(&reasons->text, &reasons->status, text);
}

static void check_payload(const record_t *r, reasons_t *reasons) {
  bool lengths = true, fragments = true, crcs = true;
  for (size_t i = 0; i < KINDS; ++i) {
    lengths = lengths && r[i].numbers[LENGTH] == PAYLOAD_LENGTH;
    fragments = fragments && r[i].numbers[FRAGMENTS] == FRAGMENT_COUNT;
    crcs = crcs && r[i].words[CRC] == r[0].words[CRC];
  }
  if (r[REQUEST].numbers[ID] == 0)
    reason(reasons, "request id is zero");
  if (!lengths)
    reason(reasons,
           "lengths (%" PRId64 ", %" PRId64 ", %" PRId64
           ") do not all equal %d",
           r[REQUEST].numbers[LENGTH], r[HANDLER].numbers[LENGTH],
           r[RESPONSE].numbers[LENGTH], PAYLOAD_LENGTH);
  if (!crcs)
    reason(reasons,
           "CRC values differ: ('%08" PRIX64 "', '%08" PRIX64 "', '%08" PRIX64
           "')",
           r[REQUEST].words[CRC], r[HANDLER].words[CRC],
           r[RESPONSE].words[CRC]);
  if (!fragments)
    reason(reasons,
           "fragment counts (%" PRId64 ", %" PRId64 ", %" PRId64
           ") do not all equal %d",
           r[REQUEST].numbers[FRAGMENTS], r[HANDLER].numbers[FRAGMENTS],
           r[RESPONSE].numbers[FRAGMENTS], FRAGMENT_COUNT);
}

/* "<what> is <text>" when a text field of record is not wanted. */
static void check_text(const record_t *record, size_t field, const char *what,
                       const char *wanted, reasons_t *reasons) {
  if (jh_span_equal(record->texts[field], jh_span(wanted)))
    return;
  reason(reasons, "%s is ", what);
  jh_put_span(&reasons->text, &reasons->status, record->texts[field]);
}

/* The session of a record against the READY record of the role that chose
 * it, then the plaintext flags and the signal of the received packet. */
static void check_link(const link_t *link, const record_t *record,
                       const char *name, jh_verify_role_t sender,
                       reasons_t *reasons) {
  if (record->words[SESSION] == 0)
    reason(reasons, "%s session is zero", name);
  else if (link->ready[sender] &&
           record->words[SESSION] != link->sessions[sender])
    reason(reasons, "%s session differs from %s READY", name,
           jh_verify_role_name(sender));
  if (record->words[SECURITY] != 0)
    reason(reasons, "%s security flags are 0x%08" PRIX64, name,
           record->words[SECURITY]);
  if (record->numbers[RSSI] < -164 || record->numbers[RSSI] >= 0)
    reason(reasons, "%s RSSI is outside the LoRa range: %" PRId64, name,
           record->numbers[RSSI]);
  if (record->numbers[SNR] < -32 || record->numbers[SNR] > 31)
    reason(reasons, "%s SNR is outside the LoRa range: %" PRId64, name,
           record->numbers[SNR]);
}

static void check_transaction(const link_t *link, const record_t *records,
                              reasons_t *reasons) {
  const record_t *handler = &records[HANDLER], *response = &records[RESPONSE];
  check_payload(records, reasons);
  check_text(handler, STATUS, "handler status", "HAL_OK", reasons);
  check_text(handler, SOURCE, "handler source", "LORA_LINK", reasons);
  if (handler->words[PEER] != addresses[JH_VERIFY_INITIATOR])
    reason(reasons, "handler peer is 0x%04" PRIX64, handler->words[PEER]);
  check_link(link, handler, "handler", JH_VERIFY_INITIATOR, reasons);
  check_text(response, STATUS, "response status", "HAL_OK", reasons);
  if (response->numbers[MATCH] != 1)
    reason(reasons, "firmware response integrity check failed");
  if (response->words[ADDRESS] != addresses[JH_VERIFY_RESPONDER])
    reason(reasons, "response source is 0x%04" PRIX64,
           response->words[ADDRESS]);
  check_link(link, response, "response", JH_VERIFY_RESPONDER, reasons);
}

/* The ids seen in each kind of record, then those in all of them and those
 * of valid transactions. */
enum { MATCHED = KINDS, VALID, LISTS };
static const char *const list_names[LISTS] = {
    "requestIds", "handlerIds", "responseIds", "matchedIds", "validIds"};

typedef struct {
  jb_vector_t ids[LISTS]; /* int64_t. */
  jb_vector_t records;    /* The records of the matched ids. */
  jb_vector_t invalid;    /* reasons_t.text of each invalid transaction. */
} summary_t;

static hal_status_t check_matched(const link_t *link, int64_t id,
                                  const transaction_t *transaction,
                                  summary_t *summary) {
  record_t records[KINDS] = {0};
  reasons_t reasons = {0};
  reasons.status = jb_string_init(&reasons.text, jb_heap_allocator());
  for (size_t i = 0; i < KINDS && reasons.status == HAL_OK; ++i) {
    const jb_json_span_t text = jh_string_span(&transaction->records[i]);
    jb_json_span_t whole = {0};
    bool matched = false;
    reasons.status = parse(&kinds[i], text, &whole, &records[i], &matched);
    if (reasons.status == HAL_OK)
      reasons.status = jh_list_push(&summary->records, text);
  }
  jh_put_int64(&reasons.text, &reasons.status, id);
  jh_put(&reasons.text, &reasons.status, ": ");
  if (reasons.status == HAL_OK)
    check_transaction(link, records, &reasons);
  if (reasons.status == HAL_OK)
    reasons.status =
        reasons.count != 0
            ? jh_list_push(&summary->invalid, jh_string_span(&reasons.text))
            : jb_vector_append(&summary->ids[VALID], &id, 1);
  jb_string_destroy(&reasons.text);
  return reasons.status;
}

static hal_status_t summarize_one(const link_t *link, int64_t id,
                                  const transaction_t *transaction,
                                  summary_t *summary) {
  hal_status_t status = HAL_OK;
  size_t present = 0;
  for (size_t i = 0; i < KINDS && status == HAL_OK; ++i)
    if (jb_string_size(&transaction->records[i]) != 0) {
      status = jb_vector_append(&summary->ids[i], &id, 1);
      ++present;
    }
  if (status != HAL_OK || present != KINDS)
    return status;
  status = jb_vector_append(&summary->ids[MATCHED], &id, 1);
  return status != HAL_OK ? status
                          : check_matched(link, id, transaction, summary);
}

static hal_status_t summarize(const link_t *link, summary_t *summary) {
  hal_status_t status = jh_list_init(&summary->records);
  if (status == HAL_OK)
    status = jh_list_init(&summary->invalid);
  for (size_t i = 0; i < LISTS && status == HAL_OK; ++i)
    status =
        jb_vector_init(&summary->ids[i], sizeof(int64_t), jb_heap_allocator());
  jb_map_iter_t at;
  if (status == HAL_OK)
    status = jb_map_first(&link->transactions, &at);
  while (status == HAL_OK) {
    const void *id = NULL, *transaction = NULL;
    status = jb_map_iter_get(&at, &id, &transaction);
    if (status == HAL_OK)
      status = summarize_one(link, *(const int64_t *)id, transaction, summary);
    if (status == HAL_OK)
      status = jb_map_next(&at);
  }
  return status == HAL_ENOENT ? HAL_OK : status;
}

static void summary_destroy(summary_t *summary) {
  for (size_t i = 0; i < LISTS; ++i)
    jb_vector_destroy(&summary->ids[i]);
  jh_list_destroy(&summary->records);
  jh_list_destroy(&summary->invalid);
}

static hal_status_t add_values(const link_t *link, const summary_t *summary,
                               jh_verify_result_t *result) {
  hal_status_t status = HAL_OK;
  for (size_t i = 0; i < LISTS && status == HAL_OK; ++i)
    status = jh_verify_add_integers(result, list_names[i],
                                    jb_vector_const_data(&summary->ids[i]),
                                    jb_vector_size(&summary->ids[i]));
  if (status == HAL_OK)
    status = jh_verify_add_integers(result, "handlerCallSequence",
                                    jb_vector_const_data(&link->calls),
                                    jb_vector_size(&link->calls));
  if (status == HAL_OK)
    status = jh_verify_add_lines(result, "firmwareFaults", &link->faults);
  if (status == HAL_OK)
    status = jh_verify_add_lines(result, "transactions", &summary->records);
  if (status == HAL_OK)
    status =
        jh_verify_add_lines(result, "invalidTransactions", &summary->invalid);
  if (status == HAL_OK)
    status = jh_verify_add_group(result, "readySessions", NULL, NULL, 0);
  for (int role = 0; role < JH_VERIFY_ROLES && status == HAL_OK; ++role)
    if (link->ready[role])
      status = jh_verify_add_number(result,
                                    jh_verify_role_name((jh_verify_role_t)role),
                                    (int64_t)link->sessions[role]);
  return status;
}

static bool increasing(const jb_vector_t *calls) {
  for (size_t i = 1; i < jb_vector_size(calls); ++i)
    if (*(const int64_t *)jb_vector_const_at(calls, i) <=
        *(const int64_t *)jb_vector_const_at(calls, i - 1))
      return false;
  return true;
}

static hal_status_t judge(const link_t *link, uint32_t minimum,
                          jh_verify_result_t *result) {
  jb_string_t *out = &result->message;
  summary_t summary = {0};
  hal_status_t status = summarize(link, &summary);
  if (status == HAL_OK)
    status = add_values(link, &summary, result);
  jh_verify_problems(result, &status, "", &link->problems);
  jh_verify_problems(result, &status, "firmware reported ", &link->faults);
  if (!link->ready[JH_VERIFY_INITIATOR] || !link->ready[JH_VERIFY_RESPONDER]) {
    jh_verify_problem(result, &status);
    jh_put(out, &status,
           "valid READY records for both declared roles were not observed");
  }
  if (!increasing(&link->calls)) {
    jh_verify_problem(result, &status);
    jh_put(out, &status,
           "handler call identifiers are not strictly increasing");
  }
  const size_t valid = jb_vector_size(&summary.ids[VALID]);
  const size_t invalid = jb_vector_size(&summary.invalid);
  if (valid < minimum) {
    jh_verify_problem(result, &status);
    jh_put(out, &status, "only ");
    jh_put_int64(out, &status, (int64_t)valid);
    jh_put(out, &status, " valid matched transactions; expected at least ");
    jh_put_int64(out, &status, minimum);
  }
  if (invalid != 0) {
    jh_verify_problem(result, &status);
    jh_put_int64(out, &status, (int64_t)invalid);
    jh_put(out, &status, " matched transaction(s) failed validation");
  }
  summary_destroy(&summary);
  return status;
}

static hal_status_t link_init(link_t *link) {
  hal_status_t status =
      jb_map_init(&link->transactions, sizeof(int64_t), sizeof(transaction_t),
                  jh_verify_compare_int64, NULL, jb_heap_allocator());
  if (status == HAL_OK)
    status = jb_vector_init(&link->calls, sizeof(int64_t), jb_heap_allocator());
  if (status == HAL_OK)
    status = jh_list_init(&link->problems);
  return status == HAL_OK ? jh_list_init(&link->faults) : status;
}

static void link_destroy(link_t *link) {
  jb_map_iter_t at;
  hal_status_t status = jb_map_first(&link->transactions, &at);
  while (status == HAL_OK) {
    const void *id = NULL, *transaction = NULL;
    void *owned = NULL;
    status = jb_map_iter_get(&at, &id, &transaction);
    if (status == HAL_OK)
      status = jb_map_find(&link->transactions, id, &owned);
    for (size_t i = 0; i < KINDS && status == HAL_OK; ++i)
      jb_string_destroy(&((transaction_t *)owned)->records[i]);
    if (status == HAL_OK)
      status = jb_map_next(&at);
  }
  jb_map_destroy(&link->transactions);
  jb_vector_destroy(&link->calls);
  jh_list_destroy(&link->problems);
  jh_list_destroy(&link->faults);
}

static hal_status_t run_pair(const jh_verify_pair_t *pair,
                             const jh_verify_options_t *options,
                             jh_verify_result_t *result) {
  link_t link = {0};
  hal_status_t status = link_init(&link);
  if (status == HAL_OK)
    status =
        jh_verify_pair_watch(pair, options->duration_ms, take, &link, result);
  if (status == HAL_OK)
    status = link.reported
                 ? judge(&link, options->minimum, result)
                 : jh_verify_pair_silent(pair, "JHCMD1 record", result);
  link_destroy(&link);
  return status;
}

static hal_status_t check(const jh_verify_options_t *options,
                          jb_string_t *message) {
  if (options->minimum >= MINIMUM_TRANSACTIONS)
    return HAL_OK;
  const hal_status_t status = jh_append(
      message, "--minimum of fixture lora_sx1262_commands must be at least 3");
  return status != HAL_OK ? status : HAL_EINVAL;
}

const jh_verify_fixture_t jh_verify_lora_sx1262_commands = {
    .name = "lora_sx1262_commands",
    .accepted = JH_VERIFY_OPT_PAIR,
    .baud = 115200u,
    .check = check,
    .duration_ms = 75000u,
    .minimum = MINIMUM_TRANSACTIONS,
    .run_pair = run_pair,
};
