#!/usr/bin/env python3
"""Bookkeeping for the Full Regressions Clang campaign (.github/workflows/full-clang.yml).

A campaign tests one commit of dev/panda, pinned by the branch full-ci/campaign,
through a fixed list of tasks. Each task is one workflow_dispatch run of
full-clang.yml on that branch, and most tasks are a single job on one runner.
The dispatcher starts at most --max-tasks tasks at a time, and only while no
other workflow run of the repository is queued or in progress.

State lives on the tested commit as commit statuses:
  full-clang/<task>  state of one task (pending, success, failure, error)
  full-clang         summary of the campaign
A failed task opens an issue labelled full-ci-failure, and the dispatcher then
starts no new task. Once every such issue is closed (a pull request merged into
dev/panda with "Fixes #N" closes it), a new campaign starts from the head of
dev/panda. When every task passes, the dispatcher opens a release pull request
from full-ci/campaign to main.

Commands:
  tasks                       print the task list
  spec TASK                   print the task's parameters as GITHUB_OUTPUT lines
  start TASK                  post the pending status of TASK on GITHUB_SHA
  finish TASK RESULT          post the result, open or close the issue, wake the dispatcher
  dispatch                    advance the campaign
  close-fixed BEFORE AFTER    close failure issues fixed by the pull requests of a push

Writes are printed instead of performed with --dry-run.
"""

import argparse
import glob
import json
import os
import re
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

REPO = os.environ.get("GITHUB_REPOSITORY", "ferrandi/PandA-bambu")
SERVER = os.environ.get("GITHUB_SERVER_URL", "https://github.com")
DEV_BRANCH = "dev/panda"
CAMPAIGN_BRANCH = "full-ci/campaign"
RELEASE_BASE = "main"
WORKFLOW = "full-clang.yml"
CONTEXT = "full-clang"
LABEL = "full-ci-failure"
PACKAGE_PREFIX = "bambu-clang-full-"
DISPATCHER_TITLE = "Full Clang dispatcher"
TASK_TITLE = re.compile(r"^Full Clang task (\S+) @ ([0-9a-f]{40})")
ACTIVE_STATES = ("queued", "in_progress", "waiting", "pending", "requested")
# A task whose run ends cancelled (error) this many times counts as failed.
MAX_ERRORS = 3
DRY_RUN = False

# ---------------------------------------------------------------------------
# Task list. The order is the order of dispatch: quick suites first, so that a
# regression stops the campaign early; the VHDL suites, which take up to a day
# per job, come last. Every task but build is one job on one runner.

GRS_COMPILERS = [f"I386_CLANG{v}" for v in (4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 16)]
OPENMP_COMPILERS = [f"I386_CLANG{v}" for v in (4, 5, 6, 7, 8, 9, 10, 11, 12, 13)]
GRS_SCRIPTS = [
    ("bambu", "generic_gcc_regression_simple_bambu.sh", ""),
    ("pretty_print", "generic_gcc_regression_simple_bambu_pretty_print.sh", "--skip-list 20071029-1"),
    ("eg", "generic_gcc_regression_simple_eg.sh", ""),
    ("eg_ext_pipelined", "generic_gcc_regression_simple_eg_ext_pipelined.sh", ""),
    ("libm", "generic_libm-tests.sh", ""),
]
SIMULATE = [
    ("softfloat", "all_clang_softfloat-tests.sh", ""),
    ("CHStone", "all_clang_CHStone-frontend.sh", ""),
    ("softfloat-vhdl", "all_clang_softfloat-tests.sh", "-c=-wH"),
    ("CHStone-vhdl", "all_clang_CHStone-frontend.sh", "-c=-wH"),
]
# Examples: (vendor, runner labels, vendor args, [(basename, script, args, batch, known issues)]).
# Each configuration of a batch (device_period) is one task.
EXAMPLES = [
    ("altera", ["self-hosted", "long", "altera", "intelFPGA"], "-c=--evaluation -t180m", [
        ("softfloat", "examples/softfloat/generic_softfloat.sh", "",
         "5CSEMA5F31C6_6.6,5CSEMA5F31C6_10.0,5SGXEA7N2F45C1_3.3,5SGXEA7N2F45C1_10.0", False),
        ("truefloat", "examples/truefloat/generic_truefloat.sh", "-c=--evaluation=CYCLES",
         "5CSEMA5F31C6_6.6,5CSEMA5F31C6_10.0,5SGXEA7N2F45C1_3.3,5SGXEA7N2F45C1_10.0", False),
        ("libm", "examples/libm/generic_libm.sh", "",
         "5SGXEA7N2F45C1_3.3,5SGXEA7N2F45C1_5.0,5SGXEA7N2F45C1_10.0", False),
        ("CHStone_O2", "examples/CHStone/generic_CHStone.sh",
         "-c=--experimental-setup=BAMBU-BALANCED-MP -c=--aligned-access",
         "5CSEMA5F31C6_10.0,5CSEMA5F31C6_15.0,5SGXEA7N2F45C1_5.0,5SGXEA7N2F45C1_10.0", False),
        ("CHStone_O3", "examples/CHStone/generic_CHStone.sh",
         "-c=--experimental-setup=BAMBU-PERFORMANCE-MP -l./examples/CHStone/chstone_list.altera",
         "5CSEMA5F31C6_10.0,5CSEMA5F31C6_15.0,5SGXEA7N2F45C1_5.0,5SGXEA7N2F45C1_10.0", False),
        ("hls_study", "examples/hls_study/generic_hls_study.sh", "", "5SGXEA7N2F45C1_2.5", False),
    ]),
    ("xilinx", ["self-hosted", "long", "xilinx"], "-c=--evaluation -t180m", [
        ("softfloat", "examples/softfloat/generic_softfloat.sh", "",
         "xc7vx330t-1ffg1157_10.0,xc7vx690t-3ffg1930_5.0,xc7vx690t-3ffg1930_10.0,xc7z020-1clg484_5.0,"
         "xc7z020-1clg484_10.0", False),
        ("truefloat", "examples/truefloat/generic_truefloat.sh", "-c=--evaluation=CYCLES",
         "xc7vx330t-1ffg1157_10.0,xc7vx690t-3ffg1930_5.0,xc7vx690t-3ffg1930_10.0,xc7z020-1clg484_5.0,"
         "xc7z020-1clg484_10.0", False),
        ("libm", "examples/libm/generic_libm.sh", "",
         "xc7vx330t-1ffg1157_10.0,xc7vx690t-3ffg1930_5.0,xc7vx690t-3ffg1930_10.0,xc7z020-1clg484_5.0,"
         "xc7z020-1clg484_10.0", False),
        ("CHStone_O2", "examples/CHStone/generic_CHStone.sh",
         "-c=--experimental-setup=BAMBU-BALANCED-MP -c=--aligned-access",
         "xc7vx330t-1ffg1157_10.0,xc7vx690t-3ffg1930_5.0,xc7vx690t-3ffg1930_10.0,xc7z020-1clg484_10.0,"
         "xc7z020-1clg484_15.0", False),
        ("CHStone_O3", "examples/CHStone/generic_CHStone.sh", "-c=--experimental-setup=BAMBU-PERFORMANCE-MP",
         "xc7vx330t-1ffg1157_10.0,xc7vx690t-3ffg1930_5.0,xc7vx690t-3ffg1930_10.0,xc7z020-1clg484_10.0,"
         "xc7z020-1clg484_15.0", False),
        ("MachSuite", "examples/MachSuite/generic_MachSuite.sh", "", "xc7vx690t-3ffg1930_10.0", False),
        ("hls_study", "examples/hls_study/generic_hls_study.sh", "", "xc7vx690t-3ffg1930_2.5", False),
    ]),
    ("lattice", ["self-hosted", "long", "lattice"], "-c=--evaluation=CYCLES -t180m", [
        ("softfloat", "examples/softfloat/generic_softfloat.sh", "", "LFE335EA8FN484C_10.0", False),
        ("truefloat", "examples/truefloat/generic_truefloat.sh", "-c=--evaluation=CYCLES",
         "LFE335EA8FN484C_10.0", False),
        ("libm", "examples/libm/generic_libm.sh", "", "LFE335EA8FN484C_10.0", True),
        ("CHStone_O2", "examples/CHStone/generic_CHStone.sh",
         "-c=--experimental-setup=BAMBU-BALANCED-MP -c=--aligned-access -l./examples/CHStone/chstone_list.lattice",
         "LFE335EA8FN484C_15.0", True),
        ("CHStone_O3", "examples/CHStone/generic_CHStone.sh",
         "-c=--experimental-setup=BAMBU-PERFORMANCE-MP -l./examples/CHStone/chstone_list.lattice",
         "LFE335EA8FN484C_15.0", True),
    ]),
]
OPENMP_DEVICE = "xc7vx690t-3ffg1930_10.0"
OPENMP_BASE = [
    ("functional", "examples/OpenMP/functional/openmp_functional.sh"),
    ("arbiter", "examples/OpenMP/functional/openmp_arbiter.sh"),
    ("axi", "examples/OpenMP/axi/openmp_axi.sh"),
    ("banked", "examples/OpenMP/banked-memory/openmp_banked.sh"),
    ("banked_cache", "examples/OpenMP/banked-memory/openmp_banked_cache.sh"),
    ("banked_allocation", "examples/OpenMP/banked-memory/openmp_banked_allocation.sh"),
]
OPENMP_COMPLEX = [
    ("GAPBS", "examples/OpenMP/GAPBS/generic_GAPBS.sh"),
    ("Mandelbrot", "examples/OpenMP/mandelbrot/generic_mb.sh"),
    ("MachSuite", "examples/MachSuite/generic_MachSuite_parallel_complete.sh"),
    ("Parallel_Queries", "examples/parallel_queries/general_bambu_reduction_1DB.sh"),
]
OPENMP_TASK = [
    ("task_arbiter", "examples/OpenMP/task/openmp_task_arb.sh"),
    ("task_banked", "examples/OpenMP/task/openmp_task_banked.sh"),
    ("task_arbiter_eval", "examples/OpenMP/task/openmp_task_eval_arb.sh"),
    ("task_banked_eval", "examples/OpenMP/task/openmp_task_eval_banked.sh"),
]
XILINX = ["self-hosted", "long", "xilinx"]
RAMULATOR_SUITES = ("smoke", "micro", "openmp", "gapbs", "polybench", "machsuite")
# Shards per long suite: mantis.py --shard=K/N runs every N-th benchmark of the
# sorted list, so that each task takes well under an hour. The counts come from
# the job times of the last complete full run (September 2026), aiming at about
# 45 minutes per shard; suites not listed run in one task.
GRS_SHARDS = {
    ("grs", "bambu"): 4, ("grs", "eg"): 4, ("grs", "eg_ext_pipelined"): 4,
    ("grs-sdc", "bambu"): 5, ("grs-sdc", "eg"): 5, ("grs-sdc", "eg_ext_pipelined"): 4,
    ("grs-sdc", "pretty_print"): 2,
    ("grs-vhdl", "bambu"): 3, ("grs-vhdl", "eg"): 3, ("grs-vhdl", "eg_ext_pipelined"): 3,
    ("grs-vhdl", "libm"): 2,
}
# Examples: shards of every device_period configuration. The Altera batches never
# finished in 24 hours, so they are split down to two benchmarks per shard.
EXAMPLE_SHARDS = {
    ("xilinx", "CHStone_O3"): 2, ("xilinx", "MachSuite"): 4,
    ("altera", "softfloat"): 3, ("altera", "truefloat"): 7, ("altera", "libm"): 7,
    ("altera", "CHStone_O2"): 7, ("altera", "CHStone_O3"): 7, ("altera", "hls_study"): 6,
}
# Task timeout in minutes: twice the target, so that a shard that hangs fails
# the task instead of holding its runner.
SHARD_TIMEOUT = 120
GRS_ARGS = "-c=--simulator=VERILATOR -t150m"
SDC_ARGS = GRS_ARGS + " -c=--speculative-sdc-scheduling --skip-list 20040705-1,20040705-2,20040629-1"
VHDL_ARGS = "-c=--simulator=MODELSIM -c=-wH"


def short_compiler(compiler):
    return compiler.replace("I386_", "").lower()


def shards(task_id, args, count):
    """(id, args) of every shard of a task; a single shard keeps the task as it is."""
    args = " ".join(args.split())
    if count <= 1:
        return [(task_id, args)]
    return [(f"{task_id}/{k}of{count}", f"{args} --shard={k}/{count}".lstrip()) for k in range(1, count + 1)]


def task_list():
    tasks = [{"id": "build", "kind": "build"}]
    for name, script, extra in SIMULATE:
        tasks.append({"id": f"simulate/{name}", "kind": "script", "runs-on": ["self-hosted", "long", "mentor"],
                      "script": script, "args": f"-c=--simulator=MODELSIM -c=--assert-debug {extra}".strip(),
                      "timeout": SHARD_TIMEOUT, "submodules": "true"})
    for group, args in (("grs", GRS_ARGS), ("grs-sdc", SDC_ARGS)):
        for name, script, extra in GRS_SCRIPTS:
            for compiler in GRS_COMPILERS:
                for task_id, task_args in shards(f"{group}/{name}/{short_compiler(compiler)}",
                                                 f"-c=--compiler={compiler} {args} {extra}",
                                                 GRS_SHARDS.get((group, name), 1)):
                    tasks.append({"id": task_id, "kind": "script", "runs-on": ["self-hosted", "long"],
                                  "script": script, "args": task_args, "timeout": SHARD_TIMEOUT,
                                  "submodules": "false"})
    # Batch tasks run .github/scripts/run-openmp-batch.sh on one device_period configuration.
    for name, script in OPENMP_BASE:
        for compiler in OPENMP_COMPILERS:
            tasks.append({"id": f"openmp/{name}/{short_compiler(compiler)}", "kind": "batch", "runs-on": XILINX,
                          "script": script, "batch": OPENMP_DEVICE, "compiler": compiler})
    for name, script in OPENMP_TASK:
        tasks.append({"id": f"openmp-task/{name}", "kind": "batch", "runs-on": XILINX, "script": script,
                      "batch": OPENMP_DEVICE, "args": "-c=--simulator=MODELSIM", "post-mortem": "true",
                      "pre": "priority-encoder" if name == "task_arbiter" else ""})
    for name, script in OPENMP_COMPLEX:
        tasks.append({"id": f"openmp-complex/{name}", "kind": "batch", "runs-on": XILINX, "script": script,
                      "batch": OPENMP_DEVICE, "compiler": "I386_CLANG13"})
    for vendor, labels, vendor_args, entries in EXAMPLES:
        for name, script, args, batch, known_issues in entries:
            for configuration in batch.split(","):
                for task_id, task_args in shards(f"examples/{vendor}/{name}/{configuration}",
                                                 f"{vendor_args} {args}", EXAMPLE_SHARDS.get((vendor, name), 1)):
                    tasks.append({"id": task_id, "kind": "batch", "runs-on": labels, "script": script,
                                  "batch": configuration, "compiler": "I386_CLANG16", "args": task_args,
                                  "timeout": SHARD_TIMEOUT if vendor != "altera" else 180,
                                  "known-issues": "true" if known_issues else "false"})
    for suite in RAMULATOR_SUITES:
        tasks.append({"id": f"ramulator/{suite}", "kind": "ramulator", "suite": suite})
    for name, script, extra in GRS_SCRIPTS:
        for compiler in GRS_COMPILERS:
            for task_id, task_args in shards(f"grs-vhdl/{name}/{short_compiler(compiler)}",
                                             f"-c=--compiler={compiler} {VHDL_ARGS} {extra}",
                                             GRS_SHARDS.get(("grs-vhdl", name), 1)):
                tasks.append({"id": task_id, "kind": "script", "runs-on": ["self-hosted", "long", "xilinx"],
                              "script": script, "args": task_args, "timeout": SHARD_TIMEOUT,
                              "submodules": "false"})
    return tasks


TASKS = task_list()
TASK_IDS = [t["id"] for t in TASKS]


def find_task(task_id):
    for task in TASKS:
        if task["id"] == task_id:
            return task
    sys.exit(f"Unknown campaign task: {task_id}")


# ---------------------------------------------------------------------------
# GitHub access through the gh CLI (GH_TOKEN in the workflow).

def gh(*args, data=None, write=False, check=True):
    if write and DRY_RUN:
        print("[dry-run] gh " + " ".join(args) + (" " + json.dumps(data) if data is not None else ""))
        return ""
    cmd = ["gh", *args]
    if data is not None:
        cmd += ["--input", "-"]
    proc = subprocess.run(cmd, input=json.dumps(data) if data is not None else None,
                          capture_output=True, text=True)
    if check and proc.returncode != 0:
        raise RuntimeError(f"gh {' '.join(args)} failed: {proc.stderr.strip()}")
    return proc.stdout


def api(path, method="GET", data=None, check=True):
    out = gh("api", "-X", method, "-H", "Accept: application/vnd.github+json", path,
             data=data, write=method != "GET", check=check)
    return json.loads(out) if out.strip() else None


def api_list(path, key=None, limit=1000):
    """GET a paginated list, optionally the list under key, newest pages first as GitHub returns them."""
    items, page = [], 1
    sep = "&" if "?" in path else "?"
    while len(items) < limit:
        body = api(f"{path}{sep}per_page=100&page={page}")
        chunk = body[key] if key else body
        items += chunk
        if len(chunk) < 100:
            break
        page += 1
    return items


def repo_path(suffix):
    return f"repos/{REPO}/{suffix}"


def branch_sha(branch):
    ref = api(repo_path(f"git/ref/heads/{branch}"), check=False)
    if not ref or "object" not in ref:
        return None
    return ref["object"]["sha"]


def run_url(run_id=None):
    return f"{SERVER}/{REPO}/actions/runs/{run_id or os.environ.get('GITHUB_RUN_ID', '')}"


def statuses(sha):
    """Return {context: latest status} for the campaign contexts of sha."""
    result, page = {}, 1
    while True:
        chunk = api(repo_path(f"commits/{sha}/status?per_page=100&page={page}"))["statuses"]
        for status in chunk:
            context = status["context"]
            if context == CONTEXT or context.startswith(CONTEXT + "/"):
                result[context] = status
        if len(chunk) < 100:
            return result
        page += 1


def attempts(status):
    """The attempt recorded in a task status: start counts it up after a cancelled or lost run."""
    match = re.search(r"attempt (\d+)", (status or {}).get("description") or "")
    return int(match.group(1)) if match else 0


def post_status(sha, context, state, description, url):
    api(repo_path(f"statuses/{sha}"), "POST",
        {"state": state, "context": context, "description": description[:140], "target_url": url})


def active_runs():
    runs = {}
    for state in ACTIVE_STATES:
        for run in api_list(repo_path(f"actions/runs?status={state}"), key="workflow_runs"):
            runs[run["id"]] = run
    return list(runs.values())


def workflow_id():
    return api(repo_path(f"actions/workflows/{WORKFLOW}"))["id"]


def dispatch_workflow(ref, **inputs):
    args = ["workflow", "run", WORKFLOW, "--repo", REPO, "--ref", ref]
    for key, value in inputs.items():
        args += ["-f", f"{key}={value}"]
    gh(*args, write=True)


def issue_title(task_id, sha):
    return f"Full regressions: {task_id} failed at {sha[:12]}"


def open_failure_issues():
    return [i for i in api_list(repo_path(f"issues?state=open&labels={LABEL}"))
            if "pull_request" not in i]


# ---------------------------------------------------------------------------
# Task side: spec, start, finish.

def previous_campaign(sha):
    """The previous campaign commit, recorded when this campaign started."""
    # Recorded by start_campaign in the first summary status, so read the whole history.
    history = [s for s in api_list(repo_path(f"commits/{sha}/statuses"), limit=100000) if s["context"] == CONTEXT]
    for status in reversed(history):
        match = re.search(r"previous ([0-9a-f]{12})", status["description"] or "")
        if match:
            return match.group(1)
    return ""


def cmd_spec(args):
    task = find_task(args.task)
    sha = os.environ["GITHUB_SHA"]
    out = {
        "kind": task["kind"],
        "package": PACKAGE_PREFIX + sha[:12],
        "runs-on": json.dumps(task.get("runs-on", ["self-hosted"])),
        "script": task.get("script", ""),
        "args": task.get("args", ""),
        "timeout": str(task.get("timeout", SHARD_TIMEOUT)),
        "submodules": task.get("submodules", "true" if task["kind"] == "batch" else "false"),
        "compiler": task.get("compiler", ""),
        "suite": task.get("suite", ""),
        "batch": task.get("batch", ""),
        "known-issues": task.get("known-issues", "false"),
        "post-mortem": task.get("post-mortem", "false"),
        "pre": task.get("pre", ""),
        "outname": task["id"].replace("/", "_"),
        "previous": previous_campaign(sha) if task["kind"] == "build" else "",
    }
    for key, value in out.items():
        print(f"{key}={value}")


def cmd_start(args):
    find_task(args.task)
    sha = os.environ["GITHUB_SHA"]
    context = f"{CONTEXT}/{args.task}"
    previous = statuses(sha).get(context)
    attempt = attempts(previous) + 1 if previous and previous["state"] in ("error", "pending") else 1
    post_status(sha, context, "pending", f"Running (attempt {attempt})", run_url())


def failed_tests(reports_dir, limit=60):
    names = []
    for path in sorted(glob.glob(os.path.join(reports_dir, "**", "*.xml"), recursive=True)):
        try:
            root = ET.parse(path).getroot()
        except (ET.ParseError, OSError):
            continue
        for case in root.iter("testcase"):
            if case.find("failure") is not None or case.find("error") is not None:
                name = case.get("name", "?")
                suite = case.get("classname")
                names.append(f"{suite}.{name}" if suite else name)
    return names[:limit], len(names)


def cmd_finish(args):
    task = find_task(args.task)
    sha = os.environ["GITHUB_SHA"]
    state = {"success": "success", "failure": "failure"}.get(args.result, "error")
    context = f"{CONTEXT}/{task['id']}"
    if state == "error":
        attempt = max(attempts(statuses(sha).get(context)), 1)
        text = f"Cancelled (attempt {attempt} of {MAX_ERRORS})"
    else:
        text = {"success": "Passed", "failure": "Failed"}[state]
    post_status(sha, context, state, text, run_url())
    title = issue_title(task["id"], sha)
    existing = [i for i in open_failure_issues() if i["title"] == title]
    if state == "failure" and not existing:
        gh("label", "create", LABEL, "--repo", REPO, "--force", "--color", "B60205",
           "--description", "A task of the full regression campaign failed", write=True, check=False)
        lines = [
            f"Task `{task['id']}` of the full regression campaign failed on {sha} ({DEV_BRANCH}).",
            "",
            f"- Run: {run_url()}",
        ]
        if task["kind"] == "script":
            lines.append(f"- Command: `./panda_regressions/hls/{task['script']} {task.get('args', '')}`")
        elif task["kind"] == "batch":
            compiler = f" -c=--compiler={task['compiler']}" if task.get("compiler") else ""
            device, period = task["batch"].split("_", 1)
            lines.append(f"- Command: `{task['script']} -c=--device-name={device} -c=--clock-period={period}"
                         f"{compiler} {task.get('args', '')}`")
        names, total = failed_tests(args.reports) if args.reports else ([], 0)
        if names:
            lines += ["", f"Failed tests ({total}):", "", "```", *names, "```"]
            if total > len(names):
                lines.append(f"... and {total - len(names)} more.")
        lines += [
            "",
            f"The campaign starts no new task while an issue labelled `{LABEL}` is open.",
            f"Fix this in a pull request to `{DEV_BRANCH}` whose description says `Fixes #<this issue>`:",
            "when it is merged, this issue is closed and a new campaign starts from the head of",
            f"`{DEV_BRANCH}`. If the failure was not a regression, re-run the failed jobs of the run above:",
            "when they pass, this issue is closed and the campaign resumes.",
        ]
        api(repo_path("issues"), "POST", {"title": title, "body": "\n".join(lines), "labels": [LABEL]})
    elif state == "success":
        for issue in existing:
            api(repo_path(f"issues/{issue['number']}/comments"), "POST",
                {"body": f"The task passed on a re-run: {run_url()}"})
            api(repo_path(f"issues/{issue['number']}"), "PATCH", {"state": "closed"})
    # Wake the dispatcher so the next task starts without waiting for the cron.
    dispatch_workflow(DEV_BRANCH, **{"after-run": os.environ.get("GITHUB_RUN_ID", "")})


# ---------------------------------------------------------------------------
# Dispatcher.

def log(message):
    print(message, flush=True)


def summary(sha, current, state, description):
    latest = current.get(CONTEXT)
    if latest and latest["state"] == state and latest["description"] == description:
        return
    post_status(sha, CONTEXT, state, description, run_url())


def start_campaign(sha, old_sha):
    log(f"Starting a new campaign at {sha} (previous {old_sha or 'none'})")
    if old_sha:
        api(repo_path(f"git/refs/heads/{CAMPAIGN_BRANCH}"), "PATCH", {"sha": sha, "force": True})
    else:
        api(repo_path("git/refs"), "POST", {"ref": f"refs/heads/{CAMPAIGN_BRANCH}", "sha": sha})
    previous = f" (previous {old_sha[:12]})" if old_sha else ""
    post_status(sha, CONTEXT, "pending", f"Campaign started{previous}", run_url())


def release(sha, dev_head):
    """Campaign passed: open the release pull request, or start the next campaign once it is closed."""
    owner = REPO.split("/")[0]
    prs = api_list(repo_path(f"pulls?state=all&base={RELEASE_BASE}&head={owner}:{CAMPAIGN_BRANCH}"), limit=100)
    if any(p["state"] == "open" for p in prs):
        log("Campaign passed; the release pull request is open")
        return "release-open"
    if any(p["head"]["sha"] == sha for p in prs):
        if dev_head != sha:
            start_campaign(dev_head, sha)
            return "restart"
        log("Campaign passed and released; dev/panda has not moved")
        return "idle"
    body = (f"Every task of the full regression campaign passed on {sha} ({DEV_BRANCH}).\n\n"
            f"Opened by the Full Regressions Clang dispatcher: {run_url()}")
    api(repo_path("pulls"), "POST", {"title": f"Release {sha[:12]} of {DEV_BRANCH}", "head": CAMPAIGN_BRANCH,
                                     "base": RELEASE_BASE, "body": body})
    log("Campaign passed; opened the release pull request")
    return "release-opened"


def step(args, own_workflow, exclude):
    """One pass over the campaign. Returns 'busy' when tasks wait for idle runners."""
    dev_head = branch_sha(DEV_BRANCH)
    campaign = branch_sha(CAMPAIGN_BRANCH)
    runs = active_runs()
    # Task runs of any campaign occupy runners; only those of this campaign hold a task.
    task_runs = []
    for run in runs:
        match = TASK_TITLE.match(run.get("display_title") or "")
        if run["workflow_id"] == own_workflow and match and run["id"] != exclude:
            task_runs.append((match.group(1), match.group(2)))
    issues = open_failure_issues()

    if args.restart and campaign != dev_head:
        start_campaign(dev_head, campaign)
        args.restart = False
        campaign = dev_head
    if campaign is None:
        if issues:
            log(f"No campaign; waiting for {len(issues)} open {LABEL} issue(s)")
            return "idle"
        start_campaign(dev_head, None)
        campaign = dev_head

    in_flight = {task_id for task_id, sha in task_runs if sha == campaign}
    current = statuses(campaign)
    state = {}
    for task_id in TASK_IDS:
        status = current.get(f"{CONTEXT}/{task_id}")
        latest = status["state"] if status else None
        if latest in ("success", "failure"):
            state[task_id] = latest
        elif latest == "error" and attempts(status) >= MAX_ERRORS:
            state[task_id] = "failure"
        elif task_id in in_flight:
            state[task_id] = "running"
        else:
            state[task_id] = "todo"
    passed = sum(1 for s in state.values() if s == "success")
    failed = [t for t, s in state.items() if s == "failure"]
    log(f"Campaign {campaign[:12]}: {passed}/{len(TASK_IDS)} passed, {len(in_flight)} running, "
        f"{len(failed)} failed; dev/panda at {dev_head[:12]}")
    if len(task_runs) > len(in_flight):
        log(f"{len(task_runs) - len(in_flight)} task run(s) of an older campaign still active")

    if failed:
        summary(campaign, current, "failure", f"Stopped: {failed[0]} failed ({passed}/{len(TASK_IDS)} passed)")
        if task_runs:
            log("Stopped by a failure; waiting for the running tasks to end")
            return "idle"
        if issues:
            log(f"Stopped by a failure; waiting for {len(issues)} open {LABEL} issue(s) to be closed")
            return "idle"
        if dev_head == campaign:
            log("Failure issues are closed but dev/panda has not moved")
            return "idle"
        start_campaign(dev_head, campaign)
        return "restart"
    if passed == len(TASK_IDS):
        summary(campaign, current, "success", f"All {passed} tasks passed")
        return release(campaign, dev_head)

    summary(campaign, current, "pending", f"{passed}/{len(TASK_IDS)} tasks passed")
    todo = [t for t in TASK_IDS if state[t] == "todo"]
    if state["build"] != "success":
        todo = [t for t in todo if t == "build"]
    slots = args.max_tasks - len(task_runs)
    if not todo or slots <= 0:
        log("Nothing to start: " + ("no free slot" if todo else "waiting for running tasks"))
        return "idle"
    busy = [r for r in runs if r["workflow_id"] != own_workflow]
    if busy:
        names = sorted({f"{r['name']} ({r['status']})" for r in busy})
        log("CI is busy: " + ", ".join(names))
        return "busy" if not task_runs else "idle"
    for task_id in todo[:slots]:
        log(f"Starting task {task_id}")
        dispatch_workflow(CAMPAIGN_BRANCH, task=task_id)
    # Let the new runs show up before another dispatcher looks at the campaign.
    for _ in range(12):
        if DRY_RUN:
            break
        time.sleep(5)
        titles = {TASK_TITLE.match(r.get("display_title") or "") for r in active_runs()}
        if {m.group(1) for m in titles if m} >= set(todo[:slots]):
            break
    return "started"


def cmd_dispatch(args):
    own_run = int(os.environ.get("GITHUB_RUN_ID") or 0)
    own_workflow = workflow_id()
    others = [r for r in active_runs() if r["workflow_id"] == own_workflow and r["id"] != own_run
              and r.get("display_title") == DISPATCHER_TITLE]
    if args.restart:
        for run in others:
            log(f"Cancelling dispatcher run {run['id']}")
            gh("run", "cancel", str(run["id"]), "--repo", REPO, write=True, check=False)
    elif any(r["id"] < own_run for r in others):
        log("An older dispatcher run is active; leaving the campaign to it")
        return
    exclude = int(args.exclude_run) if args.exclude_run else None
    deadline = time.time() + 60 * args.wait_minutes
    while True:
        outcome = step(args, own_workflow, exclude)
        while outcome == "restart" and not DRY_RUN:
            outcome = step(args, own_workflow, exclude)
        if outcome != "busy" or DRY_RUN:
            return
        if time.time() >= deadline:
            log("CI still busy; handing over to a new dispatcher run")
            dispatch_workflow(DEV_BRANCH)
            return
        time.sleep(600)
        exclude = None


# ---------------------------------------------------------------------------
# Push to dev/panda: close the failure issues its pull requests fix.

CLOSING = re.compile(r"\b(?:close[sd]?|fix(?:e[sd])?|resolve[sd]?)\s*:?\s+#(\d+)\b", re.IGNORECASE)


def cmd_close_fixed(args):
    if re.fullmatch(r"0+", args.before or "0"):
        commits = [args.after]
    else:
        compare = api(repo_path(f"compare/{args.before}...{args.after}"))
        commits = [c["sha"] for c in compare["commits"]] or [args.after]
    open_issues = {i["number"]: i for i in open_failure_issues()}
    seen = set()
    for sha in commits:
        for pr in api(repo_path(f"commits/{sha}/pulls")) or []:
            if pr["number"] in seen or not pr.get("merged_at") or pr["base"]["ref"] != DEV_BRANCH:
                continue
            seen.add(pr["number"])
            for number in map(int, CLOSING.findall(f"{pr['title']}\n{pr.get('body') or ''}")):
                if number in open_issues:
                    log(f"Closing #{number}, fixed by #{pr['number']}")
                    api(repo_path(f"issues/{number}/comments"), "POST",
                        {"body": f"Fixed by #{pr['number']}, merged into `{DEV_BRANCH}`."})
                    api(repo_path(f"issues/{number}"), "PATCH", {"state": "closed", "state_reason": "completed"})
                    del open_issues[number]


def main():
    global DRY_RUN
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dry-run", action="store_true", help="print writes instead of performing them")
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("tasks")
    for name in ("spec", "start"):
        sub.add_parser(name).add_argument("task")
    finish = sub.add_parser("finish")
    finish.add_argument("task")
    finish.add_argument("result")
    finish.add_argument("--reports", default="")
    dispatch = sub.add_parser("dispatch")
    dispatch.add_argument("--max-tasks", type=int, default=3)
    dispatch.add_argument("--wait-minutes", type=int, default=300)
    dispatch.add_argument("--restart", action="store_true")
    dispatch.add_argument("--exclude-run", default="")
    close = sub.add_parser("close-fixed")
    close.add_argument("before")
    close.add_argument("after")
    args = parser.parse_args()
    DRY_RUN = args.dry_run
    if args.command == "tasks":
        for task in TASKS:
            print(task["id"])
    elif args.command == "spec":
        cmd_spec(args)
    elif args.command == "start":
        cmd_start(args)
    elif args.command == "finish":
        cmd_finish(args)
    elif args.command == "dispatch":
        cmd_dispatch(args)
    else:
        cmd_close_fixed(args)


if __name__ == "__main__":
    main()
