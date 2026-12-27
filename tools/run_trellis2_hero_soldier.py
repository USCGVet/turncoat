#!/usr/bin/env python3
"""High-detail hero soldier reconstruction via local Microsoft TRELLIS.2-4B:
  - 25,000 target triangles (crisp gear, pouches, helmet, goggles, boots)
  - 2048x2048 PBR texture maps (BaseColor + Normal + Roughness/Metallic)
  - Uncompressed PNG textures (no WebP) for crisp WIC decode in Turncoat
"""
import os
os.environ["OPENCV_IO_ENABLE_OPENEXR"] = "1"
os.environ["PYTORCH_CUDA_ALLOC_CONF"] = "expandable_segments:True"

from pathlib import Path
from PIL import Image
import torch.nn.functional as F
import o_voxel
from trellis2.modules.image_feature_extractor import DinoV3FeatureExtractor
from trellis2.pipelines import Trellis2ImageTo3DPipeline


def _compat_extract_features(self, image):
    image = image.to(self.model.embeddings.patch_embeddings.weight.dtype)
    hidden_states = self.model.embeddings(image, bool_masked_pos=None)
    position_embeddings = self.model.rope_embeddings(image)
    layers = (
        getattr(self.model, "layer", None)
        or getattr(getattr(self.model, "model", None), "layer", None)
        or getattr(getattr(self.model, "model", None), "layers", None)
        or getattr(self.model, "layers", None)
    )
    for layer_module in layers:
        hidden_states = layer_module(hidden_states, position_embeddings=position_embeddings)
    return F.layer_norm(hidden_states, hidden_states.shape[-1:])


DinoV3FeatureExtractor.extract_features = _compat_extract_features

import sys
SRC_IMG = sys.argv[1] if len(sys.argv) > 1 else "/mnt/c/GithubProjs/turncoat/asset_src/concepts/hero_soldier_v2_camo.png"
OUT_GLB = Path(sys.argv[2] if len(sys.argv) > 2 else "/mnt/c/GithubProjs/turncoat/asset_src/raw_3d/hero_soldier_v2_camo_raw.glb")
OUT_GLB.parent.mkdir(parents=True, exist_ok=True)


def main():
    print("Loading microsoft/TRELLIS.2-4B on CUDA (25K tris, 2K PBR)...", flush=True)
    pipeline = Trellis2ImageTo3DPipeline.from_pretrained("microsoft/TRELLIS.2-4B")
    pipeline.cuda()

    img = Image.open(SRC_IMG).convert("RGB")
    print(f"Reconstructing hero soldier from {SRC_IMG} ({img.size})...", flush=True)
    mesh = pipeline.run(img, seed=42)[0]
    mesh.simplify(16777216)

    glb = o_voxel.postprocess.to_glb(
        vertices=mesh.vertices,
        faces=mesh.faces,
        attr_volume=mesh.attrs,
        coords=mesh.coords,
        attr_layout=mesh.layout,
        voxel_size=mesh.voxel_size,
        aabb=[[-0.5, -0.5, -0.5], [0.5, 0.5, 0.5]],
        decimation_target=25000,
        texture_size=2048,
        remesh=True,
        remesh_band=1,
        remesh_project=0,
        verbose=False,
    )
    glb.export(str(OUT_GLB), extension_webp=False)
    print(f"HERO_SOLDIER_DONE {OUT_GLB} ({OUT_GLB.stat().st_size / 1024:.1f} KB)", flush=True)


if __name__ == "__main__":
    main()
