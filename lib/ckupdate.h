/* ckupdate.h - a program that keeps itself up to date from its releases on GitHub. Target ckit::update (it brings
   ckit::http along).

   A release is a zip of the program's folder, attached to a GitHub release whose tag is the version ("v1.5.0").

       static const ck_update_how how = {.version = "1.4.2", .repo = "someone/program"};

       int main(void) {
           switch (ck_update_startup(&how)) {                first thing in main
           case CK_START_LEAVE: return 0;                    another copy was started in place of this one
           case CK_START_UPDATED: say_whats_new(); break;    the first start of a new version
           case CK_START_WENT_BACK: say_sorry(); break;      the new version did not work: this is the old one again
           default: break;
           }
           ... open the window, load the data ...
           ck_update_ok(&how);                               it works: the old version can go

           ck_update *u = ck_update_start(&how);             looks for a newer one, in the background
           ...
           ck_update_state s = ck_update_look(u);            every frame, or now and then
           if (s.step == CK_UPDATE_FOUND) ...                show s.version and s.notes; then ck_update_fetch(u) or ck_update_skip(u)
           if (s.step == CK_UPDATE_FETCHING) ...             show s.got of s.all
           if (s.step == CK_UPDATE_READY && asked) if (ck_update_install(u, true)) quit();
       }

   Nothing here calls back, and nothing happens that was not asked for: finding is one step, fetching another,
   installing a third. An update that is ready but was not installed is installed by ck_update_startup at the next
   start. The files of the running program are not overwritten but moved aside, so installing works while it runs,
   and the version before can be put back: if a new version is started three times without reaching ck_update_ok,
   the old one returns and that version is not offered again.
   What makes it safe: the address is https, and GitHub states the zip's SHA-256, which is checked before unpacking.
   The program's folder must be one it may write to (not under C:\Program Files). */
#ifndef CKIT_CKUPDATE_H
#define CKIT_CKUPDATE_H

#include "base.h"

typedef struct {
    const char *version; /* of the program that is running: "1.4.2" */
    const char *repo;    /* "owner/name" on GitHub; or */
    const char *url;     /* an address of your own that answers as GitHub's "latest release" does (see ckupdate.c) */
    const char *asset;   /* a part of the zip's name, to pick one of several: "win64". NULL: the first .zip */
    const char *folder;  /* the folder the zip replaces; NULL: where the running program is */
    const char *work;    /* where downloads, the version before and notes are kept; NULL: folder\update */
    const char *run;     /* what to start after installing; NULL: the running program again. "": nothing */
    double every;        /* seconds between two looks at the server; 0: a day. Sooner than that, the last answer counts */
    bool beta;           /* versions marked as pre-release count too */
    bool asked;          /* the user asked ("Check for updates"): look now, and offer a skipped version again */
} ck_update_how;

/* ---- at the start of the program ---- */
typedef enum {
    CK_START_PLAIN,     /* nothing to say */
    CK_START_UPDATED,   /* this is a new version's first start */
    CK_START_WENT_BACK, /* the new version failed to start three times: the one before is back, and this is it */
    CK_START_LEAVE,     /* files were changed and `run` was started: return from main at once */
} ck_start;
ck_start ck_update_startup(const ck_update_how *how);
/* The program came up and works. Until this is called after an update, the version before is kept. */
void ck_update_ok(const ck_update_how *how);

/* ---- looking for a newer version ---- */
typedef struct ck_update ck_update;
typedef enum {
    CK_UPDATE_CHECKING, /* asking the server */
    CK_UPDATE_CURRENT,  /* there is nothing newer (or only a version that was skipped) */
    CK_UPDATE_FOUND,    /* version and notes say what; ck_update_fetch gets it */
    CK_UPDATE_FETCHING, /* got of all bytes are there; all is -1 while unknown */
    CK_UPDATE_READY,    /* downloaded, checked and unpacked: ck_update_install, or it happens at the next start */
    CK_UPDATE_FAILED,   /* error says why. The program goes on as it is; the next start tries again */
} ck_update_step;
typedef struct {
    ck_update_step step;
    const char *version; /* the newer one: "1.5.0". "" while there is none */
    const char *notes;   /* what the release says about itself, as written there (Markdown) */
    const char *error;
    int64_t got, all;
} ck_update_state; /* the texts are good until the next ck_update_look or ck_update_close */

ck_update *ck_update_start(const ck_update_how *how); /* never NULL */
ck_update_state ck_update_look(ck_update *u);
void ck_update_fetch(ck_update *u); /* after FOUND: download, check, unpack. A download that was broken off goes on where it stopped */
void ck_update_skip(ck_update *u);  /* after FOUND: this version is not offered again, unless the user asks */
/* After READY: puts the new files in place. restart: and starts `run`; the caller then ends the program. False with
   ck_error() set if the files could not be changed; everything is then as it was. */
bool ck_update_install(ck_update *u, bool restart);
void ck_update_close(ck_update *u); /* stops what is running; a download keeps what it has. Nothing happens for NULL */

/* Which version is newer: below 0 if a is older than b, 0 if they are the same, above 0 if a is newer. "1.10" is
   newer than "1.9", a leading v does not count, and "2.0-beta.1" is older than "2.0". */
int ck_version_compare(const char *a, const char *b);

#endif
