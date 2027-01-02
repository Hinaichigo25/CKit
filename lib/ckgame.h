/* ckgame.h - umbrella header for ckit::game, a pure-C23 cross-platform game utilities toolbox.
   Links ckit::base (reusing ckmath.h's deterministic math and ck_rand, plus base.h memory/clock helpers).

   Modules (can also be included individually):
     - ckgame/ckg_math.h  : ck_v2/v3/v4, ck_iv2/iv3, column-major ck_m4, ck_quat, ck_color (HSV/HSL/sRGB/hex)
     - ckgame/ckg_col.h   : 2D/3D shapes, overlap & MTV, raycasts, swept 2D AABB, 2D spatial hash grid
     - ckgame/ckg_time.h  : fixed-timestep ck_loop, ck_timer, 30 Penner easings, springs, 2D & 3D cameras + shake
     - ckgame/ckg_input.h : button edge tracking, coyote time, action/jump buffer, stick deadzones, virtual axes
     - ckgame/ckg_data.h  : generational ck_pool, ck_weighted, ck_bag, 2D grid ck_astar, 2D/3D gradient noise & fBm */
#ifndef CKIT_CKGAME_H
#define CKIT_CKGAME_H

#include "ckgame/ckg_math.h"
#include "ckgame/ckg_col.h"
#include "ckgame/ckg_time.h"
#include "ckgame/ckg_input.h"
#include "ckgame/ckg_data.h"

#endif
