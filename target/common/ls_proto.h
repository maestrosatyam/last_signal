/* LAST SIGNAL wire contract v1. Single source of truth for every process.
 * Portable C11: builds on QNX 8.0 (qcc) and on the host for unit tests.
 * See docs/SPEC.md §2. Changes go through the vital-path owner. */
#ifndef LS_PROTO_H
#define LS_PROTO_H

#include <stdint.h>

#define LS_PROTO_VERSION 1u

/* ---- Paths ------------------------------------------------------------ */
#define LS_PATH_ODO        "/dev/odo"
#define LS_PATH_BRAKE      "/dev/brake"
#define LS_NAME_ENFORCER   "lastsignal/enforcer"   /* name_attach: ack + vitalwd */
#define LS_NAME_PLANT      "lastsignal/plant"      /* name_attach: actuator + driver input */
#define LS_NAME_VITALWD    "lastsignal/vitalwd"
#define LS_NAME_DMI        "lastsignal/dmi"        /* name_attach: das advice */
#define LS_NAME_PLANT_ACT  "lastsignal/plant_act"  /* v1 addition: SIMULATED actuator channel (pulses only) */
#define LS_SHM_STATUS      "/ls_status"
#define LS_SHM_RING_FMT    "/ls_ring_%s"           /* cycles | ticks | truth | events */

/* ---- Timing ----------------------------------------------------------- */
#define LS_CYCLE_NS          50000000ull   /* 50 ms supervision cycle */
#define LS_PLANT_STEP_NS      1000000ull   /* 1 kHz physics */
#define LS_TICK_MM                250u     /* one axle tick per 0.25 m */
#define LS_VITALWD_MISS_LIMIT       3u     /* missed heartbeats before EB */

/* ---- Pulse codes (_PULSE_CODE_MINAVAIL == 0 on QNX) -------------------- */
enum {
    LS_PULSE_TICK      = 1,  /* plant -> odo, value = tick seq (low 32) */
    LS_PULSE_CYCLE     = 2,  /* timer -> enforcer */
    LS_PULSE_HEARTBEAT = 3,  /* enforcer -> vitalwd, value = cycle (low 32) */
    LS_PULSE_ACTUATE   = 4,  /* brake -> plant, value = level | (traction_cut << 8) */
    LS_PULSE_WD_CHECK  = 5,  /* timer -> vitalwd */
};

/* ---- Message types ------------------------------------------------------ */
enum {
    LS_MSG_DRIVER_INPUT = 0x100,  /* dmi -> plant: power notch, -> enforcer: ack */
    LS_MSG_ADVICE       = 0x101,  /* das -> dmi */
    LS_MSG_ACK          = 0x102,  /* generic reply */
    LS_MSG_MA_UPDATE    = 0x103,  /* plant (lineside sim) -> enforcer: signal aspect change */
};

typedef struct {
    uint16_t version;     /* LS_PROTO_VERSION */
    uint16_t type;        /* LS_MSG_* (pulses carry no header) */
    uint32_t len;         /* bytes after the header */
    uint64_t boot_nonce;  /* changes every boot of the sender */
    uint32_t seq;         /* per-sender sequence */
    uint32_t rsvd;
    uint64_t t_mono_ns;   /* sender's monotonic clock */
} ls_hdr_t;

/* ---- Domain enums --------------------------------------------------------- */
typedef enum {
    LS_BRAKE_NONE = 0, LS_BRAKE_SERVICE = 1, LS_BRAKE_EMERGENCY = 2
} ls_brake_level_t;

typedef enum {
    LS_MODE_STANDSTILL = 0, LS_MODE_FS, LS_MODE_IND, LS_MODE_OVS, LS_MODE_WRN,
    LS_MODE_INT_SB, LS_MODE_INT_EB, LS_MODE_TRIP
} ls_mode_t;

typedef enum {
    LS_REASON_NONE = 0, LS_REASON_SBI, LS_REASON_EBI, LS_REASON_EOA_PASSED,
    LS_REASON_WATCHDOG, LS_REASON_ODO_FAULT,
    LS_REASON_STARTUP,        /* v1 addition: brake manager starts latched in EB */
    LS_REASON_FOREIGN_LATCH,  /* v1 addition: EB latch found at the brake, origin unknown */
    LS_REASON_MAX = LS_REASON_FOREIGN_LATCH
} ls_reason_t;

/* ---- Payloads ------------------------------------------------------------- */
typedef struct {            /* DCMD_LS_ODO_GET reply */
    uint64_t ticks;
    uint64_t pos_mm;
    int32_t  speed_mm_s;     /* from tick intervals, filtered */
    uint32_t tick_gaps;      /* sequence discontinuities seen */
    uint64_t t_last_tick_ns; /* capture time of the newest tick */
    uint64_t t_reply_ns;
} ls_odo_t;

typedef struct {            /* DCMD_LS_BRAKE_SET request */
    uint8_t  level;          /* ls_brake_level_t */
    uint8_t  traction_cut;   /* 1 = cut traction */
    uint8_t  reason;         /* ls_reason_t */
    uint8_t  release;        /* 1 = request release (only honoured at standstill) */
    uint32_t cycle;
} ls_brake_cmd_t;

typedef struct {            /* DCMD_LS_BRAKE_GET reply */
    uint8_t  level, traction_cut, reason, latched;
    uint32_t commands_accepted;
    uint32_t commands_rejected;
    uint64_t t_last_change_ns;
} ls_brake_state_t;

typedef struct {            /* LS_MSG_DRIVER_INPUT payload */
    int8_t   power_notch;    /* 0 = coast, 1..4 = power notches */
    uint8_t  service_brake;  /* 0..3 driver service brake */
    uint8_t  acknowledge;    /* 1 = acknowledge intervention / request release */
    uint8_t  rsvd;
} ls_driver_input_t;

typedef struct {            /* LS_MSG_ADVICE payload */
    uint8_t  action;         /* 0 power, 1 coast, 2 brake, 3 suspended (v1 addition: LS_ADVICE_SUSPENDED) */
    uint8_t  confidence_pct;
    uint16_t rsvd;
    float    model_out[3];
    uint32_t inference_us;
} ls_advice_t;

typedef struct {            /* LS_MSG_MA_UPDATE payload */
    uint32_t signal_id;
    uint8_t  aspect;         /* 0 danger, 1 caution, 2 clear */
    uint8_t  rsvd[3];
    uint64_t eoa_mm;         /* new end of authority */
} ls_ma_update_t;

/* Status snapshot in shared memory, published every cycle (seqlock). */
typedef struct {
    volatile uint32_t seqlock;   /* odd = writer active */
    uint32_t version;
    uint64_t boot_nonce;
    uint64_t cycle;
    uint64_t t_cycle_ns;
    uint8_t  mode, brake_level, reason, traction_cut;
    int32_t  speed_mm_s;
    uint64_t pos_mm;
    uint64_t eoa_mm, svl_mm;
    int32_t  v_permitted_mm_s, v_warning_mm_s, v_sbi_mm_s, v_ebi_mm_s;
    int64_t  target_dist_mm;
    int32_t  target_speed_mm_s;
    uint32_t missed_cycles;
    uint32_t tick_gaps;
    uint32_t lateness_p99_us;    /* over the last 200 cycles */
    uint32_t lateness_max_us;
    uint64_t odo_age_ns;         /* cycle start minus newest tick capture */
    /* v1 addition (appended): braking points in TRACK coordinates (mm) at the
     * CURRENT estimated speed, for the most restrictive target: the front
     * position at which the EBI / SBI / warning / permitted / indication
     * curve would be reached if the speed stayed as it is. May lie behind the
     * front (already passed). See ls_sup_points(). */
    int64_t  ebi_point_mm, sbi_point_mm, w_point_mm, p_point_mm, i_point_mm;
} ls_status_t;

/* Trace ring record: fixed 64 bytes. kind selects the meaning of a[]/b[]. */
enum { LS_TR_CYCLE = 1, LS_TR_TICK, LS_TR_TRUTH, LS_TR_EVENT };
typedef struct {
    uint16_t kind, src;
    uint32_t seq;
    uint64_t t_ns;
    int64_t  a[3];
    int32_t  b[4];
    uint64_t rsvd;
} ls_trace_t;
_Static_assert(sizeof(ls_trace_t) == 64, "trace record must be 64 bytes");

/* ---- devctl command codes ---------------------------------------------------- */
#if defined(__QNX__)
#include <devctl.h>
#define DCMD_LS_ODO_GET    __DIOF(_DCMD_MISC, 0x51, ls_odo_t)
#define DCMD_LS_BRAKE_SET  __DIOT(_DCMD_MISC, 0x52, ls_brake_cmd_t)
#define DCMD_LS_BRAKE_GET  __DIOF(_DCMD_MISC, 0x53, ls_brake_state_t)
#else
#define DCMD_LS_ODO_GET    0x51
#define DCMD_LS_BRAKE_SET  0x52
#define DCMD_LS_BRAKE_GET  0x53
#endif

/* Validate a received header. Returns 0 if acceptable. */
static inline int ls_hdr_check(const ls_hdr_t *h, uint32_t received_bytes,
                               uint16_t want_type, uint32_t want_len) {
    if (received_bytes < sizeof *h) return -1;
    if (h->version != LS_PROTO_VERSION) return -2;
    if (h->type != want_type) return -3;
    if (h->len != want_len || received_bytes < sizeof *h + want_len) return -4;
    return 0;
}

/* ==== v1 additions (backward compatible: new names only, no layout change) ====
 * Added by the vital-path owner, 2026-12-14. */

/* ---- Message classification on QNX channels ----------------------------------
 * ls_hdr_t.version is the FIRST uint16_t of every LS message, so a raw
 * MsgReceive() server classifies by it: first u16 == LS_PROTO_VERSION -> ours;
 * _IO_CONNECT (0x100) -> reply EOK; anything else -> MsgError. Do not use the
 * "type <= _IO_MAX is a system message" idiom (1 <= _IO_MAX). See ls_msg.h. */

/* ---- Trace ring names (LS_SHM_RING_FMT %s). One producer per ring. -------- */
#define LS_RING_CYCLES      "cycles"       /* enforcer OR seqloop LS_TR_CYCLE */
#define LS_RING_TICKS       "ticks"        /* odo OR seqloop LS_TR_TICK */
#define LS_RING_TRUTH       "truth"        /* plant LS_TR_TRUTH */
#define LS_RING_EV_ENFORCER "ev_enforcer"  /* LS_TR_EVENT per producer process */
#define LS_RING_EV_BRAKE    "ev_brake"
#define LS_RING_EV_VITALWD  "ev_vitalwd"
#define LS_RING_EV_SEQLOOP  "ev_seqloop"

/* ---- Trace sources (ls_trace_t.src) ---------------------------------------- */
enum { LS_SRC_ENFORCER = 1, LS_SRC_SEQLOOP = 2, LS_SRC_ODO = 3, LS_SRC_BRAKE = 4,
       LS_SRC_VITALWD = 5, LS_SRC_PLANT = 6 };

/* ---- Trace field meanings -----------------------------------------------------
 * LS_TR_CYCLE  seq=cycle (low 32)  t_ns=t_start (ls_now_ns)
 *              a[0]=lateness_ns (vs CLOCK_MONOTONIC schedule) a[1]=pos_est_mm
 *              a[2]=t_end_ns  b[0]=speed_est_mm_s  b[1]=mode
 *              b[2]=brake_level | reason<<8 | traction_cut<<16
 *              b[3]=odo_age_us (saturated at INT32_MAX; -1 = no tick yet)
 *              rsvd=missed cycles so far
 *              t_expected = t_start - lateness_ns (derived)
 * LS_TR_TICK   seq=tick seq  t_ns=t_capture  a[0]=t_emit_ns (0 = unknown)
 *              a[1]=pos_mm  a[2]=ticks received  b[0]=speed_mm_s
 *              b[1]=seq advance (1 = no gap)  b[2]=tick_gaps total  b[3]=dups total
 * LS_TR_EVENT  seq=event seq  t_ns=time  a[0]=LS_EV_* code  a[1],a[2],b[] = args below
 */
enum {
    LS_EV_START        = 1,  /* a[1]=pid */
    LS_EV_MODE         = 2,  /* a[1]=new mode a[2]=old mode b[0]=reason b[1]=cycle */
    LS_EV_BRAKE_CMD    = 3,  /* a[1]=level|cut<<8|release<<16 a[2]=errno (0=accepted) b[0]=reason */
    LS_EV_WD_TRIP      = 4,  /* a[1]=missed checks a[2]=last heartbeat cycle */
    LS_EV_ACK          = 5,  /* a[1]=ack count b[0]=accepted(1)/ignored(0) */
    LS_EV_MA           = 6,  /* a[1]=new eoa_mm a[2]=signal_id b[0]=aspect b[1]=accepted */
    LS_EV_IO_ERROR     = 7,  /* a[1]=errno a[2]=site (LS_SITE_*) */
    LS_EV_TICK_GAP     = 8,  /* a[1]=seq a[2]=missing ticks */
    LS_EV_OVERRUN      = 9,  /* a[1]=cycles skipped a[2]=cycle */
    LS_EV_DAS_SLOW     = 10, /* ARTIFICIAL slow advisor on: a[1]=delay ms a[2]=cycle */
};
enum { LS_SITE_ODO_GET = 1, LS_SITE_BRAKE_SET = 2, LS_SITE_HEARTBEAT = 3,
       LS_SITE_ACTUATE = 4, LS_SITE_DMI_WRITE = 5 };

/* ---- Tick emit stamps (optional, sim backend only) ---------------------------
 * The plant writes slot[seq & (LS_TICKSTAMP_SLOTS-1)] = {seq, t_emit_ns} BEFORE
 * MsgSendPulse(LS_PULSE_TICK, seq); odo reads it on capture to log
 * emit-vs-capture latency. If the shm object is absent or the slot's seq does
 * not match, t_emit is logged as 0 (unknown). Plain stores are fine: the
 * pulse send/receive kernel calls order them. */
#define LS_SHM_TICKSTAMP   "/ls_tickstamp"
#define LS_TICKSTAMP_SLOTS 1024u
typedef struct {
    uint32_t seq;
    uint32_t rsvd;
    uint64_t t_emit_ns;
} ls_tickstamp_t;
typedef struct {
    uint32_t version;      /* LS_PROTO_VERSION */
    uint32_t slots;        /* LS_TICKSTAMP_SLOTS */
    ls_tickstamp_t slot[LS_TICKSTAMP_SLOTS];
} ls_tickstamp_shm_t;

/* ---- Odometry origin -----------------------------------------------------------
 * ls_odo_t.pos_mm counts from 0 at odo start; track position of the train front
 * = track.txt start_mm + pos_mm. ls_odo_t.ticks = pulses RECEIVED; pos_mm is
 * sequence-derived (lost pulses still move the position and count as gaps). */

/* ---- MA update semantics --------------------------------------------------------
 * LS_MSG_MA_UPDATE: eoa_mm != 0 is an explicit end of authority (RBC-like);
 * eoa_mm == 0 means "the enforcer derives EoA from signal aspects in track.txt". */

/* ---- Pulse priorities used by the vital path ------------------------------------ */
#define LS_PRIO_PLANT     60
#define LS_PRIO_ODO       55
#define LS_PRIO_VITALWD   54
#define LS_PRIO_BRAKE     52
#define LS_PRIO_ENFORCER  50
#define LS_PRIO_ENF_INPUT 20   /* enforcer's non-vital ack/MA thread */

/* ---- Actuator contract (v1 addition, review QNX-API-REVIEW-1 M1/M5, PR-1) ------
 * Channel LS_NAME_PLANT_ACT accepts ONLY pulses; LS_PULSE_ACTUATE is no longer
 * accepted on LS_NAME_PLANT (secpol: only brake_t and vitalwd_t may connect).
 * value = level | traction_cut << 8 | source flag:
 *   from brake   : no flag. Sent on every change and every LS_ACT_REFRESH_NS.
 *   from vitalwd : LS_ACT_FROM_WD set, level = EMERGENCY. The actuator LATCHES
 *                  it (independent of /dev/brake).
 * Dead-man: once the first brake pulse has arrived, no brake pulse for
 * LS_ACT_DEADMAN_NS makes the actuator LATCH EMERGENCY.
 * An actuator latch (watchdog or dead-man) is released only when the train is
 * at standstill AND a brake pulse arrives (brake alive and deciding again). */
#define LS_ACT_FROM_WD      (1u << 16)
#define LS_ACT_REFRESH_NS   200000000ull   /* brake -> actuator refresh period */
#define LS_ACT_DEADMAN_NS   600000000ull   /* 3 missed refreshes */

/* ---- Odometry snapshot (v1 addition, review M2) -------------------------------------
 * The odometry owner (odo, or seqloop in baseline A) publishes ls_odo_t to
 * LS_SHM_ODO under a seqlock on every tick and at least every LS_ODO_PUB_NS.
 * /dev/brake reads it with ONE non-blocking attempt for its standstill check:
 * standstill = consistent read && version ok && t_reply_ns not older than
 * LS_ODO_SNAP_FRESH_NS && speed_mm_s == 0. Anything else is "not standstill". */
#define LS_SHM_ODO           "/ls_odo"
#define LS_ODO_PUB_NS        50000000ull
#define LS_ODO_SNAP_FRESH_NS 250000000ull
typedef struct {
    volatile uint32_t seqlock;
    uint32_t version;              /* LS_PROTO_VERSION */
    ls_odo_t odo;                  /* t_reply_ns = publish time (ls_now_ns) */
} ls_odo_shm_t;

/* ---- Advice hold (v1 addition) ---------------------------------------------------
 * The DAS holds its advice while the protection intervenes: brake_level >=
 * SERVICE or mode INT_SB / INT_EB / TRIP in the status snapshot. It then sends
 * action = LS_ADVICE_SUSPENDED (model outputs still filled, for the record). */
#define LS_ADVICE_SUSPENDED 3u

/* ---- Liveness snapshots for the bench (v1 addition) --------------------------------
 * Written with a seqlock by brake (on every change and every refresh,
 * <= LS_ACT_REFRESH_NS) and vitalwd (every check); read-only for the
 * exporter, which reports `health` records. A snapshot older than 1 s means
 * "not alive". Non-blocking for the writer; no new channel connections. */
#define LS_SHM_BRAKE   "/ls_brake"
#define LS_SHM_VITALWD "/ls_vitalwd"
typedef struct {
    volatile uint32_t seqlock;
    uint32_t version;              /* LS_PROTO_VERSION */
    uint32_t pid;
    uint32_t rsvd;
    uint64_t t_pub_ns;             /* ls_now_ns() at publish */
    ls_brake_state_t st;
} ls_brake_shm_t;
typedef struct {
    volatile uint32_t seqlock;
    uint32_t version;
    uint32_t pid;
    uint8_t  armed, tripped, rsvd[2];
    uint64_t t_pub_ns;
    uint32_t last_heartbeat_cycle;
    uint32_t missed_heartbeats;
    int32_t  brake_rc;             /* last /dev/brake result of the actor (-1 none) */
    uint32_t brake_attempts;
} ls_vitalwd_shm_t;

/* ---- Clock of ls_status_t.t_cycle_ns (PR-2): ls_now_ns() (ClockCycles-derived
 * on QNX), the same clock as every trace record. Only cycle LATENESS uses
 * CLOCK_MONOTONIC (the timer's own clock). */

#endif /* LS_PROTO_H */
