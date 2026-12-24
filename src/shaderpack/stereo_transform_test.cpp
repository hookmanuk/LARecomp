#include "stereo_transform.h"

#include <cstdio>
#include <string>

using larecomp::shaderpack::TransformStereo;

namespace {
int g_failed = 0;
void Check(bool ok, const char* what) {
  if (!ok) {
    ++g_failed;
    std::printf("FAILED: %s\n", what);
  }
}
size_t Count(const std::string& text, const char* what) {
  size_t n = 0;
  for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) ++n;
  return n;
}
const std::string kCommon = "#define TFETCH_INDEX(i) ((i) & 0x7FFFFFFFu)\nfloat f(uint i) { return TFETCH_INDEX(i); }\n";
const std::string kEnd = "\toPos.xyz = oPos.xyz * g_PosScale.xyz + g_PosOffset.xyz * oPos.w;\n\treturn;\n";
const std::string kVertex = kCommon +
    "void main(\n\tin uint iVertexId : SV_VertexID,\n\tout precise float4 oPos : SV_Position,\n\tout float4 oT0 : TEXCOORD0)\n{\n"
    "\tif (a) {\n" + kEnd + "\t}\n" + kEnd + "}";
const std::string kPixel = kCommon +
    "void main(\n\tin float4 iPos : SV_Position,\n\tin bool iFace : SV_IsFrontFace\n,\n\tout float4 oC0 : SV_Target0)\n{\n\toC0 = 0;\n}";
}  // namespace

int main() {
  std::string v = kVertex;
  Check(TransformStereo(v, true), "a vertex shader is transformed");
  Check(Count(v, "SV_ViewID") == 1, "one view parameter");
  Check(Count(v, "? g_ViewShift : 0.0) - g_RowShift") == 2, "every exit moves the position");
  Check(Count(v, "{\n\tg_ViewId = iViewId;\n\tg_ViewShift = ") == 1, "the view is set first in main");
  std::string m = "#define gWVP(INDEX) select(uint(8 + (INDEX)) < 256u, load(INDEX), 0.0)\n" + kVertex;
  Check(TransformStereo(m, true) &&
            m.find("#define gWVP(INDEX) EyeRow(select(uint(8 + (INDEX)) < 256u, load(INDEX), 0.0), uint(INDEX))\n") !=
                std::string::npos,
        "the matrix at c8 gets the shift in its fourth row");
  std::string p = kPixel;
  Check(TransformStereo(p, false), "a pixel shader is transformed");
  Check(Count(p, "SV_ViewID") == 1 && Count(p, "oPos.x") == 0, "a pixel shader gets the view and no shift");
  Check(p.find("static uint g_ViewId") < p.find("float f("), "the view is declared before the fetch helpers");
  std::string helped = "// pasted before `void main(`\nvoid Help(\n\tfloat a)\n{\n}\n" + kPixel;
  Check(TransformStereo(helped, false) && helped.find("g_ViewId = iViewId;") > helped.find("\nvoid main("),
        "a comment that names main is not main");
  std::string twice = p;
  Check(!TransformStereo(twice, false), "a second transform is refused");
  std::string wrong = kPixel;
  Check(!TransformStereo(wrong, true), "a pixel shader's text is refused as a vertex shader");
  std::string unknown = "void main() {}";
  Check(!TransformStereo(unknown, true), "an unknown text is refused");
  if (g_failed == 0) std::printf("stereo transform: all passed\n");
  return g_failed ? 1 : 0;
}
