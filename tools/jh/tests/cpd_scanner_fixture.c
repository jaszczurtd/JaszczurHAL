#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <wchar.h>
#include <windows.h>
#define STRING(text) L##text
#define ARG_COMPARE wcscmp
#define OPEN(path, mode) open_file(path, L##mode)
#define ARG "%ls"
static FILE *open_file(const wchar_t *path, const wchar_t *mode) {
  FILE *file = NULL;
  return _wfopen_s(&file, path, mode) == 0 ? file : NULL;
}
static int present(const wchar_t *name) {
  return GetEnvironmentVariableW(name, NULL, 0) != 0;
}
int wmain(int argc, wchar_t **argv) {
#else
#define STRING(text) text
#define ARG_COMPARE strcmp
#define OPEN(path, mode) fopen(path, mode)
#define ARG "%s"
static int present(const char *name) { return getenv(name) != NULL; }
int main(int argc, char **argv) {
#endif
  if (present(STRING("JH_TEST_OMIT_CPD_REPORT")))
    return 0;
  if (argc != 15 || ARG_COMPARE(argv[1], STRING("cpd")) != 0 ||
      ARG_COMPARE(argv[2], STRING("--minimum-tokens")) != 0 ||
      ARG_COMPARE(argv[4], STRING("--language")) != 0 ||
      ARG_COMPARE(argv[6], STRING("--file-list")) != 0 ||
      ARG_COMPARE(argv[8], STRING("--format")) != 0 ||
      ARG_COMPARE(argv[9], STRING("xml")) != 0 ||
      ARG_COMPARE(argv[10], STRING("--report-file")) != 0 ||
      ARG_COMPARE(argv[12], STRING("--relativize-paths-with")) != 0 ||
      ARG_COMPARE(argv[14], STRING("--no-fail-on-violation")) != 0)
    return 2;
  /* JH_TEST_CPD_DUPLICATE reports the first two listed sources as one
   * duplicate group, with the absolute paths of the list. */
  char sources[2][4096] = {{0}};
  int listed = 0;
  if (present(STRING("JH_TEST_CPD_DUPLICATE"))) {
    FILE *list = OPEN(argv[7], "rb");
    if (list == NULL)
      return 3;
    while (listed < 2 && fgets(sources[listed], sizeof sources[listed], list)) {
      sources[listed][strcspn(sources[listed], "\r\n")] = '\0';
      if (strpbrk(sources[listed], "&<>\"") != NULL)
        return 5;
      ++listed;
    }
    if (fclose(list) != 0)
      return 4;
  }
  FILE *report = OPEN(argv[11], "wb");
  if (report == NULL)
    return 3;
  /* The gate tests supply overlapping token ranges in the checkout used as
   * the scanner's working directory. Keep the report data with the tests. */
  if (present(STRING("JH_TEST_CPD_COVERAGE"))) {
    FILE *fixture = ARG_COMPARE(argv[5], STRING("python")) == 0
                        ? OPEN(STRING("scripts.xml"), "rb")
                        : OPEN(STRING("production.xml"), "rb");
    int ok = 0;
    if (fixture != NULL) {
      char buffer[4096];
      size_t count;
      while ((count = fread(buffer, 1, sizeof buffer, fixture)) != 0)
        if (fwrite(buffer, 1, count, report) != count)
          break;
      ok = count == 0 && feof(fixture);
      ok = fclose(fixture) == 0 && ok;
    }
    return fclose(report) == 0 && ok ? 0 : 4;
  }
  int result = fputs("<pmd-cpd>", report);
  if (listed == 2) {
    for (int i = 0; i < 2 && result >= 0; ++i)
      result =
          fprintf(report, "<file path=\"%s\" totalNumberOfTokens=\"200\"/>",
                  sources[i]);
    if (result >= 0)
      result = fputs("<duplication tokens=\"120\" lines=\"9\">", report);
    for (int i = 0; i < 2 && result >= 0; ++i)
      result = fprintf(report,
                       "<file path=\"%s\" line=\"%d\" begintoken=\"1\" "
                       "endtoken=\"120\"/>",
                       sources[i], i + 1);
    if (result >= 0)
      result = fputs("</duplication>", report);
  }
  if (result >= 0)
    result = fprintf(report, "<!-- " ARG " " ARG " --></pmd-cpd>\n", argv[5],
                     argv[3]);
  return fclose(report) == 0 && result >= 0 ? 0 : 4;
}
