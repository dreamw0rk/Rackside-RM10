"""Create a renderer overlay for a separate source build of Enhanced 1.3.9."""

import argparse
import hashlib
from pathlib import Path
import shutil

SHA256 = "74e34be3beec6ad70820e65353ed1bb4a354548ffaf014adead708b0093a4e4b"


def overlay(source, destination):
    raw = source.read_bytes()
    if hashlib.sha256(raw).hexdigest() != SHA256:
        raise ValueError("Expected the unmodified VideoDecoderRenderer.m from v1.3.9")
    lines = raw.decode().splitlines(keepends=True)

    def before(line, expected, new):
        if expected not in lines[line - 1]:
            raise ValueError(f"Check upstream hook at {line}")
        lines[line - 1] = new + "\n" + lines[line - 1]

    before(33, "VideoToolbox", '#import "RM10Color.h"')
    before(123, "};", "    uint32_t rm10Generation;")
    before(1298, "", "    RM10Color *_rm10Color;")
    before(1974, "}", "    _rm10Color = nil;")
    before(
        3552,
        "handleDecompressionOutput",
        """        if (self->_rm10Color && frameContext) {
            [self->_rm10Color attach:imageBuffer number:frameContext->frameNumber
                          generation:frameContext->rm10Generation];
        }""",
    )
    before(
        3858,
        "VTDecompressionOutputCallbackRecord",
        """    const char *rm10OptIn = getenv("RM10_ADAPTIVE_422");
    if (rm10OptIn && strcmp(rm10OptIn,"1")==0 && videoFormat==VIDEO_FORMAT_H265 &&
        _activeRendererMode==MLActiveVideoRendererModeEnhanced &&
        _streamWidth==2304 && _streamHeight==1440 && !_enableHdr && !_enable10BitSdr) {
        _rm10Color = [RM10Color new];
    }""",
    )
    before(
        5333,
        "MLYCbCr",
        """            if (_rm10Color && !processedFrame) {
                id<MTLTexture> recovered = RM10Texture(workingFrame,_textureCache,commandBuffer);
                if (recovered) uvTexture = recovered;
            }""",
    )
    before(
        6697,
        "VIDEO_FORMAT_MASK_H264",
        """    uint32_t rm10Generation = [_rm10Color prepare:data length:length];""",
    )
    before(
        6791,
        "frameNumber",
        "                    frameContext->rm10Generation = rm10Generation;",
    )
    root = Path(__file__).resolve().parent
    destination.mkdir(parents=True, exist_ok=False)
    for h in (
        root / "RM10Color.h",
        root.parent / "residual.h",
        root.parent / "extension.h",
        root.parent / "vt422.h",
    ):
        shutil.copyfile(h, destination / h.name)
    (destination / "VideoDecoderRenderer.m").write_text("".join(lines))
    shader = (
        raw.decode()
        .split("static NSString *const kMetalShaderSource = ", 1)[1]
        .split('";\n', 1)[0]
    )
    (destination / "shader.inc").write_text(
        "static NSString *const kMetalShaderSource = " + shader + '";\n'
    )


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("renderer", type=Path)
    p.add_argument("output", type=Path)
    args = p.parse_args()
    overlay(args.renderer, args.output)
