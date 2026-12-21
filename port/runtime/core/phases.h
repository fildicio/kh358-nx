/* KHDAYS_PROFILE: where the time of a second goes, by phase of the frame (the replacement models' posing,
 * cloth and skinning, the shadows, the 3D list's finish and interpolation, the renderer's steps), said
 * once a second in the log (events.c) beside the `wait:` line. Any thread may count; off, a phase costs
 * one test. */
#ifndef KHDAYS_PHASES_H
#define KHDAYS_PHASES_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum KhdaysPhase {
    KHDAYS_PHASE_MODEL_LOAD,    /* a replacement model read and set up (models.cpp load) */
    KHDAYS_PHASE_MODEL_POSE,    /* its bones posed for a draw, the cloth not counted */
    KHDAYS_PHASE_MODEL_CLOTH,   /* its secondary motion (apply_model_secondary) */
    KHDAYS_PHASE_MODEL_SKIN,    /* its vertices skinned, projected and handed to the 3D */
    KHDAYS_PHASE_HD_DECODE,     /* HD replacement pictures decoded (textures.c) */
    KHDAYS_PHASE_SHADOW_RECORD, /* the character shadows' captures (character_shadow.c) */
    KHDAYS_PHASE_SHADOW_FINISH, /* their receivers built and clipped */
    KHDAYS_PHASE_G3D_FINISH,    /* a 3D list clipped, sorted and put through the viewport */
    KHDAYS_PHASE_INTERP,        /* the 3D between two of the game's frames (g3d_interp.c) */
    KHDAYS_PHASE_RENDER_PREP,   /* the renderer's CPU work for a picture before its upload */
    KHDAYS_PHASE_RENDER_SUBMIT, /* its upload, passes recorded and submitted */
    KHDAYS_PHASE_CAPTURE,       /* the VBlank's frame package filled (display.c, the game's thread) */
    KHDAYS_PHASE_CAP_UI,        /* its parts: the UI elements' per-VBlank steps */
    KHDAYS_PHASE_CAP_2D,        /* the 2D described, its memory tracked (or the reference drawn) */
    KHDAYS_PHASE_CAP_ELEMENTS,  /* the elements' records into the package */
    KHDAYS_PHASE_CAP_3D,        /* the 3D list and textures into the package */
    KHDAYS_PHASE_CAP_SOFT3D,    /* the software 3D (when the window does not draw it) */
    KHDAYS_PHASE_CAP_COLLECT,   /* of cap elements: khdays_ui_collect */
    KHDAYS_PHASE_CAP_COMMANDS,  /* of cap elements: the KH2 parts' and minimap's images (*_commands) */
    KHDAYS_PHASE_C2_DESCRIBE,   /* of cap 2d: both engines described */
    KHDAYS_PHASE_C2_TRACK,      /* of cap 2d: its memory's pages compared and copied */
    KHDAYS_PHASE_C2_WIDE,       /* of cap 2d: the HUD's place beside a wide 3D (describe_wide) */
    KHDAYS_PHASE_C2_HD2D,       /* of cap 2d: the mods' HD 2D tiles mapped */
    KHDAYS_PHASE_C3_COPY,       /* of cap 3d: the list copied */
    KHDAYS_PHASE_C3_MARKS,      /* of cap 3d: the HD textures marked, the parts' 3D images */
    KHDAYS_PHASE_C3_TRACK,      /* of cap 3d: the texture pages compared and copied */
    KHDAYS_PHASE_CAP_SAME,      /* a VBlank's check against the picture taken last (display.c unchanged) */
    KHDAYS_PHASE_P_DECIDE,      /* the window's prepare (onescreen.c): the situation decided */
    KHDAYS_PHASE_P_COMPOSE,     /* of prepare: khdays_composition_for */
    KHDAYS_PHASE_P_MODEL,       /* of prepare: the camp menu's model window */
    KHDAYS_PHASE_P_IMAGES,      /* of prepare: the shop window, the orb and khdays_onescreen_images */
    KHDAYS_PHASE_SK_PARTIAL,    /* of skin: a mesh split per triangle (gpu_skin_partial), slim pass and records */
    KHDAYS_PHASE_SK_RECORDS,    /* of skin: a GPU-skinned mesh's key pass and per-triangle records */
    KHDAYS_PHASE_SK_CPU,        /* of skin: a mesh the CPU skins and records */
    KHDAYS_PHASE_PO_SETUP,      /* of model pose: from the draw's start to its joints' posing (nodes read, own motion) */
    KHDAYS_PHASE_PO_JOINTS,     /* of model pose: the joints placed (spine, limbs' reach, stretches, hands), skin made */
    KHDAYS_PHASE_PO_KH2,        /* of model pose: held weapons, the KH2 motions played, given poses, the face */
    KHDAYS_PHASE_PO_TWIST,      /* of model pose: bones.txt's twists and the cuffs */
    KHDAYS_PHASE_SK_CULL,       /* of skin: a piece's box tests (left out wholly past a side) */
    KHDAYS_PHASE_SK_SAFE,       /* of skin: its safe-box test and the GPU request (lights, viewport, palette) */
    KHDAYS_PHASE_SK_REST,       /* of skin: the CPU's whole-model work after the pieces (the loop's tail) */
    KHDAYS_PHASE_SK_HEAD,       /* of skin: a piece's first checks, its picture and scroll (before the box test) */
    KHDAYS_PHASE_SK_PREP,       /* of skin: after the box test, before the safe-box test (buffers, light, gates) */
    KHDAYS_PHASE_COUNT
} KhdaysPhase;

/* Whether KHDAYS_PROFILE is set. */
int khdays_phases_on(void);
/* The counter now (0 when off): the start of a phase. */
unsigned long long khdays_phase_start(void);
/* Counts the time from `started` to now as one run of `phase`; _more adds it to the run already counted. */
void khdays_phase_end(KhdaysPhase phase, unsigned long long started);
void khdays_phase_more(KhdaysPhase phase, unsigned long long started);
/* Writes each phase's milliseconds and runs since the last call, and starts again (events.c, each second). */
void khdays_phases_second(void);
/* The phases over 1 ms since the last call, longest first (at most six): "skin 3.1, capture 5.0" (events.c's `late:' line, the game's thread's
 * alone; the once a second report is apart). Whether or not they are wanted, the count starts again. */
void khdays_phases_since(char *line, int size);
/* Where one slow run of something went: _begin, a _step after each part of it (its name's time added up), and _end logs
 * the parts, longest first, when the whole took `ms` or more (300 lines a run of the game). One thread, a static. */
typedef struct KhdaysSteps {
    unsigned long long began, at;
    int count;
    struct {
        const char *name;
        unsigned long long ticks;
    } part[16];
} KhdaysSteps;
void khdays_steps_begin(KhdaysSteps *s);
void khdays_steps_step(KhdaysSteps *s, const char *name);
void khdays_steps_end(KhdaysSteps *s, const char *what, double ms);
/* Milliseconds in a span of the counter khdays_phase_start reads. */
double khdays_phase_ms(unsigned long long ticks);

#ifdef __cplusplus
}

/* A phase from here to the end of the scope. */
struct KhdaysPhaseScope {
    KhdaysPhase phase;
    unsigned long long started;
    explicit KhdaysPhaseScope(KhdaysPhase p) : phase(p), started(khdays_phase_start()) {}
    ~KhdaysPhaseScope()
    {
        khdays_phase_end(phase, started);
    }
    KhdaysPhaseScope(const KhdaysPhaseScope &) = delete;
    KhdaysPhaseScope &operator=(const KhdaysPhaseScope &) = delete;
};
#endif

#endif
