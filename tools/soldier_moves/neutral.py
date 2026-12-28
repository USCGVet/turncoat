import torch, numpy as np, sys
from kimodo.skeleton.definitions import SOMASkeleton77
s = SOMASkeleton77()
n = s.neutral_joints.numpy()
np.savez(sys.argv[1], neutral=n, names=np.array(s.bone_order_names), parents=s.joint_parents.numpy(), offs=(s.global_rot_offsets.numpy() if hasattr(s, "global_rot_offsets") else np.zeros(0)), relaxed=s.relaxed_hands_rest_pose.numpy())
np.set_printoptions(precision=3, suppress=True)
for i in list(range(0, 16)) + list(range(39, 45)) + list(range(67, 77)): print(i, s.bone_order_names[i], int(s.joint_parents[i]), n[i])
print("offsets from the standard T pose:", hasattr(s, "global_rot_offsets"))
if hasattr(s, "global_rot_offsets"):
    g = s.global_rot_offsets.numpy(); print(g[0], g[12], g[67])
