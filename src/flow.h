#ifndef FLOW_H
#define FLOW_H

#include "common.h"

typedef struct {
    int   cases;         /* 1: 3D cases, 0: flat covers */
    int   reflections;
    float alpha;         /* whole flow, for tab changes */
    float launch;        /* 0..1: the selected case flies at the camera */
    float time;
    float lift;          /* 0..1: info card open, the flow steps back and left */
    int   umd_homebrew;  /* homebrew (and games without boxart) shown as UMD discs */
} FlowStyle;

int  flow_init(void);              /* loads the UMD face (data/ui/umd.bin) */
void flow_render(int tab, float pos, const FlowStyle *st);
/* screen rectangle of the selected case (for overlays), after flow_render */
void flow_center_rect(float *x, float *y, float *w, float *h);

#endif
