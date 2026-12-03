// The color exactly as the theme has it, unlit and untouched by Quick 3D's
// color handling, so the grid is as faint on a light theme as on a dark one.
void MAIN()
{
    FRAGCOLOR = vec4(lineColor.rgb, 1.0);
}
