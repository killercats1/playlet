#!/usr/bin/env python3
"""Write a PS4 .gp4 package project for every file under a staging folder.

Usage: make_gp4.py <staging_dir> <content_id> <out.gp4>
Paths in the gp4 are relative to the staging folder, so run PkgTool from there.
"""
import os
import sys
import time
from xml.sax.saxutils import quoteattr


def main():
    root, content_id, out = sys.argv[1], sys.argv[2], sys.argv[3]
    files, dirs = [], set()
    for base, subdirs, names in os.walk(root):
        subdirs.sort()
        for name in sorted(names):
            rel = os.path.relpath(os.path.join(base, name), root).replace(os.sep, "/")
            if rel.endswith(".gp4"):
                continue
            files.append(rel)
            parts = rel.split("/")[:-1]
            for i in range(1, len(parts) + 1):
                dirs.add("/".join(parts[:i]))

    def tree(prefix, depth):
        lines = []
        kids = sorted(d for d in dirs if d.count("/") == depth and (not prefix or d.startswith(prefix + "/")))
        for d in kids:
            name = d.split("/")[-1]
            inner = tree(d, depth + 1)
            pad = "\t" * (depth + 2)
            if inner:
                lines.append("%s<dir targ_name=%s>" % (pad, quoteattr(name)))
                lines.extend(inner)
                lines.append("%s</dir>" % pad)
            else:
                lines.append("%s<dir targ_name=%s />" % (pad, quoteattr(name)))
        return lines

    ts = time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime())
    xml = [
        '<?xml version="1.0"?>',
        '<psproject xmlns:xsd="http://www.w3.org/2001/XMLSchema" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" fmt="gp4" version="1000">',
        "\t<volume>",
        "\t\t<volume_type>pkg_ps4_app</volume_type>",
        "\t\t<volume_id>PS4VOLUME</volume_id>",
        "\t\t<volume_ts>%s</volume_ts>" % ts,
        '\t\t<package content_id=%s passcode="00000000000000000000000000000000" storage_type="digital50" app_type="full" />' % quoteattr(content_id),
        '\t\t<chunk_info chunk_count="1" scenario_count="1">',
        "\t\t\t<chunks>",
        '\t\t\t\t<chunk id="0" layer_no="0" label="Chunk #0" />',
        "\t\t\t</chunks>",
        '\t\t\t<scenarios default_id="0">',
        '\t\t\t\t<scenario id="0" type="sp" initial_chunk_count="1" label="Scenario #0">0</scenario>',
        "\t\t\t</scenarios>",
        "\t\t</chunk_info>",
        "\t</volume>",
        '\t<files img_no="0">',
    ]
    for f in files:
        xml.append("\t\t<file targ_path=%s orig_path=%s />" % (quoteattr(f), quoteattr(f)))
    xml.append("\t</files>")
    xml.append("\t<rootdir>")
    xml.extend(tree("", 0))
    xml.append("\t</rootdir>")
    xml.append("</psproject>")
    with open(out, "w", newline="\n") as fh:
        fh.write("\n".join(xml) + "\n")


if __name__ == "__main__":
    main()
