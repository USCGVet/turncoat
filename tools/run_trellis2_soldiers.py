#!/usr/bin/env python3
"""Run Microsoft TRELLIS.2-4B in WSL2 to reconstruct Turncoat's Coalition (T1) & OPFOR (T2)
3D tactical soldiers from clean A-pose concept art into game-ready 10K-tri 1K-PBR GLBs.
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

# Compatibility shim for transformers 5.x DINOv3ViTModel (layers moved under model.model.layer / layers)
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

CONCEPTS = [
    ("soldier_t1_raw.glb", "/mnt/c/GithubProjs/turncoat/asset_src/concepts/coalition_soldier_apose.jpg"),
    ("soldier_t2_raw.glb", "/mnt/c/GithubProjs/turncoat/asset_src/concepts/opfor_soldier_apose.png"),
]
OUT_DIR = Path("/mnt/c/GithubProjs/turncoat/asset_src/raw_3d")
OUT_DIR.mkdir(parents=True, exist_ok=True)


def main():
    print("Loading microsoft/TRELLIS.2-4B on CUDA...", flush=True)
    pipeline = Trellis2ImageTo3DPipeline.from_pretrained("microsoft/TRELLIS.2-4B")
    pipeline.cuda()

    for out_name, img_path in CONCEPTS:
        out_path = OUT_DIR / out_name
        if out_path.exists():
            print(f"Skipping existing {out_path}", flush=True)
            continue
        print(f"Reconstructing {out_name} from {img_path}...", flush=True)
        img = Image.open(img_path).convert("RGB")
        mesh = pipeline.run(img)[0]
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
            texture_size=1024,
            remesh=True,
            remesh_band=1,
            remesh_project=0,
            verbose=True,
        )
        glb.export(str(out_path), extension_webp=False)
        print(f"Exported {out_path} ({out_path.stat().st_size / 1024:.1f} KB)", flush=True)

    print("TRELLIS2_SOLDIERS_DONE", flush=True)


if __name__ == "__main__":
    main()
