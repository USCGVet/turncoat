#!/usr/bin/env python3
"""Batch-reconstruct Turncoat's 5 hero 1P/3P weapons via local Microsoft TRELLIS.2-4B
in a single GPU model load (12,000 tris, 2048x2048 PBR).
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

SRC_DIR = Path("/mnt/c/GithubProjs/turncoat/asset_src/concepts/weapons")
OUT_DIR = Path("/mnt/c/GithubProjs/turncoat/asset_src/raw_3d/weapons")
OUT_DIR.mkdir(parents=True, exist_ok=True)

WEAPONS = ["fp_assault", "fp_support", "fp_antitank", "fp_sniper", "fp_medic"]


def main():
    todo = [w for w in WEAPONS if not (OUT_DIR / f"{w}_raw.glb").exists() and (SRC_DIR / f"{w}.png").exists()]
    if not todo:
        print("All 5 hero weapon raw GLBs already exist!", flush=True)
        return

    print(f"Loading microsoft/TRELLIS.2-4B on CUDA for {len(todo)} hero weapons...", flush=True)
    pipeline = Trellis2ImageTo3DPipeline.from_pretrained("microsoft/TRELLIS.2-4B")
    pipeline.cuda()

    for idx, wname in enumerate(todo, 1):
        src_img = SRC_DIR / f"{wname}.png"
        out_glb = OUT_DIR / f"{wname}_raw.glb"
        print(f"[{idx}/{len(todo)}] Reconstructing {wname}...", flush=True)
        img = Image.open(src_img).convert("RGB")
        mesh = pipeline.run(img, seed=100 + idx)[0]
        mesh.simplify(16777216)
        glb = o_voxel.postprocess.to_glb(
            vertices=mesh.vertices,
            faces=mesh.faces,
            attr_volume=mesh.attrs,
            coords=mesh.coords,
            attr_layout=mesh.layout,
            voxel_size=mesh.voxel_size,
            aabb=[[-0.5, -0.5, -0.5], [0.5, 0.5, 0.5]],
            decimation_target=12000,
            texture_size=2048,
            remesh=True,
            remesh_band=1,
            remesh_project=0,
            verbose=False,
        )
        glb.export(str(out_glb), extension_webp=False)
        print(f"  Exported {out_glb.name} ({out_glb.stat().st_size / 1024:.1f} KB)", flush=True)

    print("TRELLIS2_WEAPONS_DONE", flush=True)


if __name__ == "__main__":
    main()
