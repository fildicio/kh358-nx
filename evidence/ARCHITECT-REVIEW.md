# Architect review of your uncommitted step 1 (13 Dec) -- already applied in your files, keep them
1. picquad.vert.glsl: `uniform Params {...} Params;` did not compile with uam (block name = instance name): renamed the block to type_Params. Both shaders now compile with the Switch's uam (checked in Docker). Re-check any new shader the same way is impossible for you: keep block names `type_X` like the generated ones.
2. onescreen_deko3d.c: the queue's Graphics flag, the 16x scratch and the picture's UsageRender layout applied even with pic_raster = off (off must be byte-identical): now gated on `raster_queue = pic_raster != 0`. Do not undo.
3. The draw recording: copy compose2d_deko3d.c:3700-3770 (the 2D quads into an image), the state deko3d needs fully bound before dkCmdBufDraw:
   dkCmdBufBindRenderTargets(picture view) -> SetViewports + SetScissors (output size) -> RasterizerState (cullMode None) ->
   DepthStencilState memset 0 (no depth target: every test off, NOT the defaults) -> ColorState (blend OFF: your quads replace or discard) ->
   ColorWriteState (RGBA) -> BindShaders(GraphicsMask, {vert, frag}, 2) -> a DUMMY vertex attrib/buffer state (DkVtxAttribState {0,0,0,4x32,Float,0},
   DkVtxBufferState {16,0}, BindVtxBuffers with any valid extent) even though the vertex stage uses gl_VertexID ->
   storage buffer binding 0 per stage, uniform buffers per stage (vertex: Base at 0, Params at 1 -- as picquad.vert.glsl declares) ->
   images/samplers for the fragment (the same handles the lean compute binds) -> dkCmdBufDraw(Triangles, 6 * records, 1, 0, 0) ->
   dkCmdBufBindRenderTargets(NULL, 0, NULL) -> dkCmdBufBarrier(DkBarrier_Full, DkInvalidateFlags_Image | L2Cache) BEFORE the compute passes read/write the picture.
