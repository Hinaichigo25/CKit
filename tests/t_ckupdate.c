#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckhash.h"
#include "ckpack.h"
#include "ckpath.h"
#include "ckserve.h"
#include "ckthread.h"
#include "cktime.h"
#include "ckupdate.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define TMP "tests/bin/update_tmp"
#define APP TMP "/app"

/* A stand-in for GitHub: says which release is the latest, and hands out its zip. */
static ck_serve *server;
static atomic_int asked, quit, fetched;
static char *release; /* what /latest answers; NULL: 404 */
static char *zip_bytes;
static size_t zip_len;
static ck_lock lock;
static void serve(void *ctx) {
    (void)ctx;
    ck_request r;
    while (!atomic_load(&quit)) {
        if (!ck_serve_next(server, &r, 0.05)) continue;
        ck_lock_take(&lock);
        if (!strcmp(r.path, "/latest")) {
            atomic_fetch_add(&asked, 1);
            if (release) ck_serve_answer(server, 200, "application/json", release, 0);
            else ck_serve_answer(server, 404, "application/json", "{\"message\": \"Not Found\"}", 0);
        } else if (!strcmp(r.path, "/app.zip")) {
            atomic_fetch_add(&fetched, 1);
            ck_serve_answer(server, 200, "application/zip", zip_bytes, zip_len);
        } else ck_serve_answer(server, 500, "text/plain", "broken", 0);
        ck_lock_give(&lock);
    }
}
/* The release the server offers from now on: a zip with these files, under this tag. */
static void offer(const char *tag, const char *asset, const char *digest, bool inner_folder, bool prerelease) {
    char path[300], name[300];
    snprintf(path, sizeof path, TMP "/made-%s.zip", tag);
    ck_zip_new *z = ck_zip_begin(path);
    static const char *const files[][2] = {{"app.txt", "program "}, {"lib/code.txt", "library "}, {"lib/deep/more.txt", "more "}, {"new in this one.txt", "new "}};
    for (size_t i = 0; i < 4; i++) {
        char text[100];
        snprintf(text, sizeof text, "%s%s", files[i][1], tag);
        snprintf(name, sizeof name, "%s%s", inner_folder ? "program-1.0/" : "", files[i][0]);
        ck_zip_add(z, name, text, strlen(text), 0);
    }
    ck_zip_end(z);
    uint8_t sum[CK_SHA256];
    char hex[2 * CK_SHA256 + 1];
    ck_lock_take(&lock);
    free(zip_bytes), free(release);
    zip_bytes = ck_read_file(path, &zip_len);
    ck_sha256(zip_bytes, zip_len, sum), ck_hex(sum, CK_SHA256, hex);
    release = ck_format("{\"tag_name\": \"%s\", \"prerelease\": %s, \"body\": \"What is new in %s:\\n- everything\", \"assets\": ["
                        "{\"name\": \"notes.txt\", \"browser_download_url\": \"%s/none\", \"size\": 1},"
                        "{\"name\": \"%s\", \"browser_download_url\": \"%s/app.zip\", \"size\": %zu%s%s%s}]}",
                        tag, prerelease ? "true" : "false", tag, ck_serve_address(server), asset, ck_serve_address(server), zip_len, digest ? ", \"digest\": \"sha256:" : "",
                        digest ? (*digest ? digest : hex) : "", digest ? "\"" : "");
    ck_lock_give(&lock);
}
static bool holds(const char *path, const char *text) {
    size_t len;
    char *got = ck_read_file(path, &len);
    bool same = got && !strcmp(got, text);
    free(got);
    return same;
}
/* Looks until the step is no longer `while_step`, for a few seconds at most. */
static ck_update_state settle(ck_update *u, ck_update_step while_step) {
    ck_update_state s = ck_update_look(u);
    for (double started = ck_seconds(); s.step == while_step && ck_seconds() - started < 10; s = ck_update_look(u)) ck_sleep(0.01);
    return s;
}
static void fresh_app(void) { /* version 1.0.0 as installed, with something of the user's beside it */
    ck_remove_tree(TMP);
    ck_make_dirs(APP "/lib/deep");
    ck_write_file(APP "/app.txt", "program v1.0.0", 14), ck_write_file(APP "/lib/code.txt", "library v1.0.0", 14);
    ck_write_file(APP "/lib/deep/more.txt", "more v1.0.0", 11), ck_write_file(APP "/settings.txt", "the user's own", 14);
}

CTEST_SUITE("updates") {
    CTEST("which version is newer") {
        CHECK(ck_version_compare("1.4.2", "1.5.0") < 0 && ck_version_compare("1.5.0", "1.4.2") > 0 && ck_version_compare("1.5.0", "1.5.0") == 0);
        CHECK(ck_version_compare("1.10", "1.9") > 0 && ck_version_compare("v1.5.0", "1.5.0") == 0 && ck_version_compare("1.5", "1.5.0") == 0 && ck_version_compare("1.5", "1.5.1") < 0);
        CHECK(ck_version_compare("2.0-beta.1", "2.0") < 0 && ck_version_compare("2.0", "2.0.0-rc1") > 0 && ck_version_compare("2.0-beta.2", "2.0-beta.10") < 0);
        CHECK(ck_version_compare("2.0-alpha", "2.0-beta") < 0 && ck_version_compare("2.0-beta", "2.0-BETA") == 0 && ck_version_compare("2.0-beta", "1.9.9") > 0);
        CHECK(ck_version_compare("2024.12.24", "2025.1.2") < 0 && ck_version_compare("", "") == 0 && ck_version_compare("", "0.0.1") < 0 && ck_version_compare("3", "2.99.99") > 0);
    }
    CTEST("found, fetched, installed, and the old one let go") {
        fresh_app();
        server = ck_serve_open(0);
        CHECK(server != NULL);
        if (!server) return;
        ck_thread *t = ck_thread_start(serve, NULL, 0);
        char *url = ck_format("%s/latest", ck_serve_address(server));
        ck_update_how how = {.version = "1.0.0", .url = url, .folder = APP, .run = "", .asset = "win64"};
        offer("v1.2.0", "program-win64.zip", "", false, false);

        CHECK(ck_update_startup(&how) == CK_START_PLAIN);
        ck_update *u = ck_update_start(&how);
        ck_update_state s = settle(u, CK_UPDATE_CHECKING);
        CHECK(s.step == CK_UPDATE_FOUND && !strcmp(s.version, "1.2.0") && !strcmp(s.notes, "What is new in v1.2.0:\n- everything") && !*s.error);
        CHECK(!ck_update_install(u, false)); /* not before it is fetched */
        CHECK_EQ_STR(ck_error(), "There is no update ready to install");
        ck_sleep(0.1);
        CHECK(ck_update_look(u).step == CK_UPDATE_FOUND && atomic_load(&fetched) == 0); /* nothing is fetched unasked */
        ck_update_fetch(u);
        s = settle(u, CK_UPDATE_FETCHING);
        CHECK(s.step == CK_UPDATE_READY && s.got == (int64_t)zip_len && s.all == s.got && atomic_load(&fetched) == 1);
        CHECK(holds(APP "/app.txt", "program v1.0.0") && holds(APP "/update/new/app.txt", "program v1.2.0")); /* ready, and nothing touched yet */
        CHECK(ck_update_install(u, true)); /* run is "": nothing is started */
        CHECK(holds(APP "/app.txt", "program v1.2.0") && holds(APP "/lib/code.txt", "library v1.2.0") && holds(APP "/lib/deep/more.txt", "more v1.2.0"));
        CHECK(holds(APP "/new in this one.txt", "new v1.2.0") && holds(APP "/settings.txt", "the user's own"));
        CHECK(holds(APP "/update/old/app.txt", "program v1.0.0") && holds(APP "/update/old/lib/deep/more.txt", "more v1.0.0") && ck_file_size(APP "/update/new") == -1);
        CHECK(ck_file_size(APP "/update/program-win64.zip") == -1 && ck_update_look(u).step == CK_UPDATE_CURRENT);
        ck_update_close(u);

        how.version = "1.2.0"; /* the new program starts */
        CHECK(ck_update_startup(&how) == CK_START_UPDATED);
        ck_update_ok(&how);
        CHECK(ck_file_size(APP "/update/old") == -1 && ck_update_startup(&how) == CK_START_PLAIN && holds(APP "/app.txt", "program v1.2.0"));
        ck_update_ok(&how); /* said again: nothing happens */

        /* the same version on the server: nothing newer; and the server is not asked again the same day */
        int before = atomic_load(&asked);
        u = ck_update_start(&how);
        CHECK(settle(u, CK_UPDATE_CHECKING).step == CK_UPDATE_CURRENT);
        ck_update_close(u);
        offer("v1.3.0", "program-win64.zip", "", true, false);
        u = ck_update_start(&how);
        CHECK(settle(u, CK_UPDATE_CHECKING).step == CK_UPDATE_CURRENT && atomic_load(&asked) == before + 1); /* asked once: the new version's first look */
        ck_update_close(u);
        how.asked = true; /* "Check for updates" asks at once */
        u = ck_update_start(&how);
        s = settle(u, CK_UPDATE_CHECKING);
        CHECK(s.step == CK_UPDATE_FOUND && !strcmp(s.version, "1.3.0") && atomic_load(&asked) == before + 2);
        ck_update_skip(u); /* "not this one" */
        CHECK(ck_update_look(u).step == CK_UPDATE_CURRENT);
        ck_update_close(u);
        how.asked = false;
        u = ck_update_start(&how);
        CHECK(settle(u, CK_UPDATE_CHECKING).step == CK_UPDATE_CURRENT && atomic_load(&asked) == before + 2); /* skipped: not offered, not asked */
        ck_update_close(u);
        how.asked = true; /* unless the user asks */
        u = ck_update_start(&how);
        CHECK(settle(u, CK_UPDATE_CHECKING).step == CK_UPDATE_FOUND);

        /* fetched but not installed: the next start installs it. The zip has one folder around everything */
        ck_update_fetch(u);
        CHECK(settle(u, CK_UPDATE_FETCHING).step == CK_UPDATE_READY && holds(APP "/update/new/lib/code.txt", "library v1.3.0"));
        ck_update_close(u);
        how.asked = false;
        CHECK(ck_update_startup(&how) == CK_START_LEAVE && holds(APP "/app.txt", "program v1.3.0") && holds(APP "/update/old/app.txt", "program v1.2.0"));

        /* 1.3.0 never says it works: at its third start, 1.2.0 comes back and 1.3.0 is not offered again */
        how.version = "1.3.0";
        CHECK(ck_update_startup(&how) == CK_START_UPDATED && ck_update_startup(&how) == CK_START_PLAIN && holds(APP "/app.txt", "program v1.3.0"));
        CHECK(ck_update_startup(&how) == CK_START_LEAVE);
        CHECK(holds(APP "/app.txt", "program v1.2.0") && holds(APP "/lib/deep/more.txt", "more v1.2.0") && holds(APP "/settings.txt", "the user's own"));
        how.version = "1.2.0";
        CHECK(ck_update_startup(&how) == CK_START_WENT_BACK && ck_update_startup(&how) == CK_START_PLAIN);
        CHECK(ck_file_size(APP "/update/old") == -1 && ck_file_size(APP "/update/bad") == -1);
        u = ck_update_start(&how);
        CHECK(settle(u, CK_UPDATE_CHECKING).step == CK_UPDATE_CURRENT);
        ck_update_close(u);

        atomic_store(&quit, 1);
        ck_thread_join(t);
        ck_serve_close(server);
        free(url);
    }
    CTEST("what can go wrong leaves the program as it is") {
        fresh_app();
        atomic_store(&quit, 0);
        server = ck_serve_open(0);
        CHECK(server != NULL);
        if (!server) return;
        ck_thread *t = ck_thread_start(serve, NULL, 0);
        char *url = ck_format("%s/latest", ck_serve_address(server));
        ck_update_how how = {.version = "1.0.0", .url = url, .folder = APP, .work = TMP "/work", .run = "", .asked = true};

        /* a zip that is not the one GitHub described */
        offer("v2.0.0", "program.zip", "0000000000000000000000000000000000000000000000000000000000000000", false, false);
        ck_update *u = ck_update_start(&how);
        CHECK(settle(u, CK_UPDATE_CHECKING).step == CK_UPDATE_FOUND);
        ck_update_fetch(u);
        ck_update_state s = settle(u, CK_UPDATE_FETCHING);
        CHECK(s.step == CK_UPDATE_FAILED && *s.error && ck_file_size(TMP "/work/new") == -1 && ck_file_size(TMP "/work/ready.json") == -1 && holds(APP "/app.txt", "program v1.0.0"));
        printf("  a zip with the wrong checksum: %s\n", s.error);
        CHECK(!ck_update_install(u, false));
        ck_update_close(u);
        CHECK(ck_update_startup(&how) == CK_START_PLAIN && ck_file_size(TMP "/work/program.zip") == -1);

        /* no digest given: installed all the same (the address is what is trusted then); work in a folder of its own */
        offer("v2.0.0", "program.zip", NULL, false, false);
        u = ck_update_start(&how);
        CHECK(settle(u, CK_UPDATE_CHECKING).step == CK_UPDATE_FOUND);
        ck_update_fetch(u);
        CHECK(settle(u, CK_UPDATE_FETCHING).step == CK_UPDATE_READY && holds(TMP "/work/new/app.txt", "program v2.0.0") && ck_file_size(APP "/update") == -1);
        ck_update_close(u); /* closed without installing: it stays ready */
        CHECK(ck_file_size(TMP "/work/ready.json") > 0);

        /* older, a pre-release, a release without a zip for us, no release at all, a server that is not there */
        static const struct { const char *tag, *asset; bool pre, beta; ck_update_step expect; } cases[] = {
            {"v0.9.0", "program.zip", false, false, CK_UPDATE_CURRENT}, {"v3.0.0-beta.1", "program.zip", true, false, CK_UPDATE_CURRENT},
            {"v3.0.0-beta.1", "program.zip", true, true, CK_UPDATE_FOUND}, {"v3.0.0", "program-linux.tar.gz", false, false, CK_UPDATE_CURRENT},
            {"v3.0.0", "../evil.zip", false, false, CK_UPDATE_CURRENT},
        };
        for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
            offer(cases[i].tag, cases[i].asset, "", false, cases[i].pre);
            how.beta = cases[i].beta;
            u = ck_update_start(&how);
            CHECK(settle(u, CK_UPDATE_CHECKING).step == cases[i].expect);
            ck_update_close(u);
        }
        how.beta = false;
        ck_lock_take(&lock);
        free(release), release = NULL;
        ck_lock_give(&lock);
        u = ck_update_start(&how);
        CHECK(settle(u, CK_UPDATE_CHECKING).step == CK_UPDATE_CURRENT); /* a project without releases yet */
        ck_update_close(u);
        ck_lock_take(&lock);
        release = ck_strdup("this is not JSON");
        ck_lock_give(&lock);
        u = ck_update_start(&how);
        s = settle(u, CK_UPDATE_CHECKING);
        CHECK(s.step == CK_UPDATE_FAILED && !strcmp(s.error, "The server's answer about updates can't be read"));
        ck_update_close(u);
        atomic_store(&quit, 1);
        ck_thread_join(t);
        ck_serve_close(server);
        u = ck_update_start(&how);
        s = settle(u, CK_UPDATE_CHECKING);
        CHECK(s.step == CK_UPDATE_FAILED && strstr(s.error, "Can't reach 127.0.0.1") != NULL);
        ck_update_close(u);
        u = ck_update_start(&(ck_update_how){.version = "1.0.0"}); /* nowhere to look */
        s = ck_update_look(u);
        CHECK(s.step == CK_UPDATE_FAILED && !strcmp(s.error, "An update needs the running version, and a GitHub repo or an address"));
        ck_update_fetch(u), ck_update_skip(u);
        ck_update_close(u);
        ck_update_close(NULL);
        CHECK(ck_update_startup(&(ck_update_how){0}) == CK_START_PLAIN);

        /* a file of the program that can't be moved (it is open without leave to): everything is put back */
        how.version = "1.0.0";
        FILE *held = fopen(APP "/lib/deep/more.txt", "rb");
        CHECK(held != NULL);
        ck_start got = ck_update_startup(&how);
        if (held) fclose(held);
        if (got == CK_START_PLAIN) { /* Windows let nobody move it */
            CHECK(holds(APP "/app.txt", "program v1.0.0") && holds(APP "/lib/code.txt", "library v1.0.0") && holds(APP "/lib/deep/more.txt", "more v1.0.0"));
            CHECK(ck_file_size(APP "/new in this one.txt") == -1 && holds(TMP "/work/new/app.txt", "program v2.0.0") && ck_file_size(TMP "/work/ready.json") > 0);
            CHECK(ck_update_startup(&how) == CK_START_LEAVE); /* the next start, with the file free */
        }
        CHECK(holds(APP "/app.txt", "program v2.0.0") && holds(APP "/lib/deep/more.txt", "more v2.0.0") && holds(TMP "/work/old/app.txt", "program v1.0.0"));
        free(url), free(release), free(zip_bytes);
        release = zip_bytes = NULL;
        ck_remove_tree(TMP);
    }
}
CTEST_MAIN()
