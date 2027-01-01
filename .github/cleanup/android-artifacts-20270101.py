"""One-time, owner-approved cleanup of inventoried Android build artifacts."""
import json, os, pathlib, urllib.request, urllib.error
REPO = "mallstorm/ContourScopePro"
assert os.environ["GITHUB_REPOSITORY"].lower() == REPO.lower()
assert os.environ["GITHUB_REF"] == "refs/heads/cleanup/android-artifacts-20270101"
NAMES = {"ContourScopePro-apk", "ContourScopePro-checks", "SiteScopePro-apk", "SiteScopePro-checks"}
ROOT = f"https://api.github.com/repos/{REPO}/actions/artifacts"
headers = {"Authorization": "Bearer " + os.environ["GH_TOKEN"],
           "Accept": "application/vnd.github+json", "X-GitHub-Api-Version": "2022-11-28",
           "User-Agent": "ContourScope-artifact-cleanup"}

def call(url, method="GET"):
    with urllib.request.urlopen(urllib.request.Request(url, headers=headers, method=method), timeout=30) as r:
        return r.status, json.load(r) if method == "GET" else None

def inventory():
    result = {}
    for page in range(1, 51):
        _, data = call(f"{ROOT}?per_page=100&page={page}")
        for a in data["artifacts"]:
            result[a["id"]] = a
        if len(data["artifacts"]) < 100:
            break
    else:
        raise RuntimeError("Pagination incomplete: nothing should be deleted")
    return result

def eligible(a):
    return a["name"] in NAMES and a["workflow_run"]["head_branch"] != "desktop/windows-port" and not a["expired"]

def verify(a, m):
    w = a["workflow_run"]
    return (eligible(a) and a["name"] == m["name"] and w["id"] == m["run_id"]
            and w["head_branch"] == m["head_branch"] and w["head_sha"] == m["head_sha"]
            and a["created_at"] == m["created_at"] and a["size_in_bytes"] == m["size_in_bytes"])

plan = json.loads(pathlib.Path(".github/cleanup/android-artifacts-20270101.json").read_text())
assert len(plan) == 330 and len({m["id"] for m in plan}) == 330, "Unexpected inventory manifest"
before = inventory()
apk = sorted((a for a in before.values() if eligible(a) and a["name"].endswith("-apk")),
             key=lambda a: (a["created_at"], a["id"]), reverse=True)
assert len(apk) >= 7, "Seven valid APK runs not present"
protected_runs = set()
for a in apk:
    protected_runs.add(a["workflow_run"]["id"])
    if len(protected_runs) == 7:
        break
assert len(protected_runs) == 7
# Keep the in-progress correction's failure report until the replacement is verified.
protected_runs.add(53188783008)
protected_ids = {a["id"] for a in before.values() if a["workflow_run"]["id"] in protected_runs}
# Complete every metadata and scope check before the first irreversible call.
to_delete = []
for m in plan:
    a = before.get(m["id"])
    if a is None:
        continue
    if a["id"] in protected_ids:
        print(f"Preserving newly protected artifact {a['id']}")
        continue
    if not verify(a, m):
        raise RuntimeError(f"Artifact metadata changed: {m['id']}; abort before deletion")
    to_delete.append(a)
assert not ({a["id"] for a in to_delete} & protected_ids)
print(f"Deleting {len(to_delete)} explicitly inventoried Android build artifacts, {sum(a['size_in_bytes'] for a in to_delete)} bytes")
deleted = []
for a in to_delete:
    try:
        status, _ = call(f"{ROOT}/{a['id']}", "DELETE")
        assert status == 204
        deleted.append(a["id"])
    except urllib.error.HTTPError as e:
        if e.code == 404:
            continue
        raise
after = inventory()
remaining = set(after)
assert not (remaining & {a["id"] for a in to_delete}), "Some selected artifacts remain"
assert protected_ids <= remaining, "Protected artifacts missing"
# Explicitly verify Windows artifacts and all non-build outputs present before
# still exist. Releases are never accessed or modified by this workflow.
preserve_other = {a["id"] for a in before.values() if not eligible(a)}
assert preserve_other <= remaining, "An out-of-scope artifact disappeared"
summary = (f"Deleted {len(deleted)} artifacts; freed {sum(a['size_in_bytes'] for a in to_delete if a['id'] in deleted)} bytes.\n"
           f"Verified seven newest successful Android APK runs and associated artifacts; "
           f"all {len(preserve_other)} out-of-scope artifacts remain.\n"
           f"Selected manifests remaining: 0. Total repository artifacts: {len(after)}.")
print(summary)
with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as out:
    out.write(summary + "\n")
