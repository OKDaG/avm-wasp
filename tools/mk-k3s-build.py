#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Write a Kubernetes manifest (namespace, ConfigMap, Pod) that builds the
WASP image on a cluster node with wasp-image/build-in-pod.sh.

Usage: mk-k3s-build.py <node> <hostPath> > manifest.yaml
"""
import base64
import io
import os
import sys
import tarfile

here = os.path.dirname(os.path.abspath(__file__))
wi = os.path.join(here, "..", "wasp-image")
files = {
    "build-in-pod.sh": os.path.join(wi, "build-in-pod.sh"),
    "config.seed": os.path.join(wi, "config.seed"),
    "0001-ath79-add-avm-fritzx490-wasp.patch":
        os.path.join(wi, "patches", "0001-ath79-add-avm-fritzx490-wasp.patch"),
    "qca9558_avm_fritzx490-wasp.dts":
        os.path.join(wi, "files", "target", "linux", "ath79", "dts",
                     "qca9558_avm_fritzx490-wasp.dts"),
}


def rootfs_b64():
    """wasp-image/rootfs as a base64 tar, file modes kept, owner root."""
    buf = io.BytesIO()
    root = os.path.join(wi, "rootfs")
    with tarfile.open(fileobj=buf, mode="w") as tar:
        for top, dirs, names in sorted(os.walk(root)):
            dirs.sort()
            for n in sorted(names):
                path = os.path.join(top, n)
                info = tar.gettarinfo(path, os.path.relpath(path, root))
                info.uid = info.gid = 0
                info.uname = info.gname = "root"
                with open(path, "rb") as f:
                    tar.addfile(info, f)
    text = base64.b64encode(buf.getvalue()).decode()
    return "\n".join(text[i:i + 76] for i in range(0, len(text), 76))


def block(text, indent):
    pad = " " * indent
    return "\n".join(pad + line if line else "" for line in text.splitlines())


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    node, host_path = sys.argv[1], sys.argv[2]
    ns = "build-wasp"
    out = []
    out.append(f"""apiVersion: v1
kind: Namespace
metadata:
  name: {ns}
---
apiVersion: v1
kind: ConfigMap
metadata:
  name: wasp-build
  namespace: {ns}
data:""")
    for key, path in files.items():
        out.append(f"  {key}: |")
        out.append(block(open(path).read(), 4))
    out.append("  rootfs.tar.b64: |")
    out.append(block(rootfs_b64(), 4))
    out.append(f"""---
apiVersion: v1
kind: Pod
metadata:
  name: wasp-build
  namespace: {ns}
spec:
  restartPolicy: Never
  nodeSelector:
    kubernetes.io/hostname: {node}
  containers:
    - name: build
      image: debian:13-slim
      command: ["/bin/sh", "-c"]
      args:
        - sh /cfg/build-in-pod.sh; echo EXIT=$?; sleep 43200
      resources:
        requests:
          cpu: "4"
          memory: 4Gi
        limits:
          memory: 16Gi
      volumeMounts:
        - name: cfg
          mountPath: /cfg
        - name: build
          mountPath: /build
  volumes:
    - name: cfg
      configMap:
        name: wasp-build
    - name: build
      hostPath:
        path: {host_path}
        type: DirectoryOrCreate""")
    print("\n".join(out))


if __name__ == "__main__":
    main()
