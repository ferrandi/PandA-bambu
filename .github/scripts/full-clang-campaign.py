#!/usr/bin/env python3
"""Bookkeeping for the Full Regressions Clang campaign (.github/workflows/full-clang.yml).

A campaign tests one commit of dev/panda, pointed at by the branch
full-ci/campaign, through the list of tasks that this script defines at that
commit. Each task is one workflow_dispatch run of full-clang.yml on the branch
full-ci/campaign-<sha12>, which stays at the campaign commit, and most tasks
are a single job on one runner. The dispatcher starts at most --max-tasks tasks at a
time, and only while no other workflow run of the repository is queued or in
progress. Dispatcher runs share a concurrency group, so only one of them works
at a time and a wake-up that arrives meanwhile waits for it.

State lives on the tested commit as commit statuses:
  full-clang/<task>  state of one task (pending, success, failure, error)
  full-clang         summary of the campaign
A failed task opens an issue labelled full-ci-failure, and the dispatcher then
starts no new task. So does a task whose run is cancelled or lost MAX_ERRORS
times, which points at the CI rather than at the code. Once every such issue is
closed (a pull request merged into dev/panda with "Fixes #N" closes it), a new
campaign starts from the head of dev/panda. When every task passes, the
dispatcher pins the commit on a branch full-ci/release-<sha12>, which nothing
moves afterwards, and opens a release pull request from it to main. A pull
request opened with GITHUB_TOKEN triggers no workflow, so the dispatcher then
runs the release gate of the workflow on that branch: its jobs report the
checks that the protection of main requires, and pass only if the campaign
passed on the commit.

Every wake-up of the dispatcher comes from a push to dev/panda, the end of a
task run, a dispatcher run that hands over, or the cron; GitHub runs the cron
only from the default branch, so it starts with the first release. gh calls
are retried on transient errors, and a dispatcher pass that still fails is
retried by the same run, so an API error does not end the chain of wake-ups.

Only dispatcher runs move full-ci/campaign: a manual restart leaves a request
(a branch full-ci/restart-<run>) and wakes the dispatcher, which removes the
request only once the campaign contains its commit. The dispatcher records each
attempt of a task when it dispatches the run, so a run that ends before its
first job counts against MAX_ERRORS too; a dispatch that GitHub rejects does not.

Commands:
  tasks                       print the task list
  spec TASK                   print the task's parameters as GITHUB_OUTPUT lines
  start TASK                  post the pending status of TASK on GITHUB_SHA
  finish TASK [RESULT]        post the result, open or close the issue, wake the dispatcher;
                              without RESULT it is derived from the job results in $NEEDS
  dispatch                    advance the campaign
  restart                     ask the dispatcher for a new campaign from the head of dev/panda
  release-gate                pass only if the campaign passed on GITHUB_SHA
  close-fixed BEFORE AFTER    close failure issues fixed by the pull requests of a push

Writes are printed instead of performed with --dry-run.
"""

import argparse
import datetime
import glob
import json
import os
import re
import subprocess
import sys
import time
import urllib.parse
import xml.etree.ElementTree as ET

REPO = os.environ.get("GITHUB_REPOSITORY", "ferrandi/PandA-bambu")
SERVER = os.environ.get("GITHUB_SERVER_URL", "https://github.com")
DEV_BRANCH = "dev/panda"
CAMPAIGN_BRANCH = "full-ci/campaign"
CAMPAIGN_REF = re.compile(r"^full-ci/campaign-([0-9a-f]{12})$")
RESTART_PREFIX = "full-ci/restart-"
RESTART_REF = re.compile(r"^full-ci/restart-(\d+)-(\d+)$")  # the names cmd_restart gives
RELEASE_REF = re.compile(r"^full-ci/release-([0-9a-f]{12})$")
ISSUE_SHA = re.compile(r" failed at ([0-9a-f]{12})$")  # the commit in a failure issue title
RELEASE_PREFIX = "full-ci/release-"
SCRIPT = ".github/scripts/full-clang-campaign.py"
RELEASE_BASE = "main"
WORKFLOW = "full-clang.yml"
CONTEXT = "full-clang"
LABEL = "full-ci-failure"
PACKAGE_PREFIX = "bambu-clang-full-"
DISPATCHER_TITLE = "Full Clang dispatcher"
TASK_TITLE = re.compile(r"^Full Clang task (\S+) @ ([0-9a-f]{40})")
GATE_TITLE = re.compile(r"^Full Clang release gate @ ([0-9a-f]{40})")
# The checks that the protection of main requires, as GitHub Actions check runs. A pull
# request opened with GITHUB_TOKEN triggers no workflow, so the dispatcher runs the
# release gate of full-clang.yml on the release branch to report them.
RELEASE_CHECKS = ("build / build", "success")
ACTIONS_APP_ID = 15368  # the GitHub Actions app, which main's required checks name
# gh failures worth retrying: server errors, rate limits and network trouble.
TRANSIENT = re.compile(r"HTTP (?:5\d\d|429)|rate limit|timeout|timed out|connection (?:reset|refused)|"
                       r"\bEOF\b|TLS handshake|temporary failure", re.IGNORECASE)
# A dispatch that GitHub answered with a client error created no run. Any other failure
# (a server error, a broken connection, no answer at all) may have created one.
REJECTED = re.compile(r"HTTP 4(?!08|29)\d\d")
RETRY_DELAYS = (10, 30, 90)
# Pause of the dispatcher before it retries a pass that failed on a GitHub API error.
ERROR_PAUSE = 300
ACTIVE_STATES = ("queued", "in_progress", "waiting", "pending", "requested")
# A task whose run ends cancelled (error), or is lost with its status left
# pending, this many times counts as failed and opens an issue.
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
# The whole Ramulator long suite ran in 295 minutes in December 2026, so one suite
# fits well in this timeout.
RAMULATOR_TIMEOUT = 360
# Tasks with a longer timeout hold a runner for hours: at most --max-long-tasks of
# them run at once (default 1), so that the other runners stay free for pull requests.
LONG_TASK_MINUTES = 180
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
        tasks.append({"id": f"ramulator/{suite}", "kind": "ramulator", "suite": suite,
                      "timeout": RAMULATOR_TIMEOUT})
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


def find_task(task_id):
    for task in TASKS:
        if task["id"] == task_id:
            return task
    sys.exit(f"Unknown campaign task: {task_id}")


# ---------------------------------------------------------------------------
# GitHub access through the gh CLI (GH_TOKEN in the workflow).

def gh(*args, data=None, write=False, check=True, retry=None):
    """Run gh. Reads, and writes that are safe to repeat (retry=True), are retried on
    transient errors; other writes are not, since a failed one may have taken effect."""
    if write and DRY_RUN:
        print("[dry-run] gh " + " ".join(args) + (" " + json.dumps(data) if data is not None else ""),
              file=sys.stderr)
        return ""
    if retry is None:
        retry = not write
    cmd = ["gh", *args]
    if data is not None:
        cmd += ["--input", "-"]
    for delay in (*RETRY_DELAYS, None):
        proc = subprocess.run(cmd, input=json.dumps(data) if data is not None else None,
                              capture_output=True, text=True)
        if proc.returncode == 0 or not retry or delay is None or not TRANSIENT.search(proc.stderr):
            break
        # On stderr: the stdout of spec is the GITHUB_OUTPUT of its step.
        print(f"gh {' '.join(args)} failed ({proc.stderr.strip()[:200]}); retrying in {delay} s",
              file=sys.stderr, flush=True)
        time.sleep(delay)
    if check and proc.returncode != 0:
        raise RuntimeError(f"gh {' '.join(args)} failed: {proc.stderr.strip()}")
    return proc.stdout


def api(path, method="GET", data=None, check=True):
    # PATCH, PUT, DELETE and posting a commit status can be repeated; other POSTs cannot.
    retry = method != "POST" or "/statuses/" in path
    out = gh("api", "-X", method, "-H", "Accept: application/vnd.github+json", path,
             data=data, write=method != "GET", check=check, retry=retry)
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


def run_url(run_id=None, attempt=None):
    """The URL of a run attempt; by default the one this script runs in."""
    if run_id is None:
        run_id = os.environ.get("GITHUB_RUN_ID", "")
        attempt = os.environ.get("GITHUB_RUN_ATTEMPT")
    url = f"{SERVER}/{REPO}/actions/runs/{run_id}"
    return f"{url}/attempts/{attempt}" if attempt else url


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


def dispatch_workflow(ref, retry=False, **inputs):
    args = ["workflow", "run", WORKFLOW, "--repo", REPO, "--ref", ref]
    for key, value in inputs.items():
        args += ["-f", f"{key}={value}"]
    gh(*args, write=True, retry=retry)


def wake_dispatcher():
    """Start a dispatcher run. Retried: a duplicate wake-up only waits in the concurrency group."""
    dispatch_workflow(DEV_BRANCH, retry=True)


def campaign_ref(sha):
    """The branch that task runs of the campaign at sha are dispatched on: it never moves."""
    return f"{CAMPAIGN_BRANCH}-{sha[:12]}"


def ensure_branch(branch, sha):
    current = branch_sha(branch)
    if current is None:
        api(repo_path("git/refs"), "POST", {"ref": f"refs/heads/{branch}", "sha": sha})
    elif current != sha:
        sys.exit(f"Branch {branch} exists and is not at {sha}")


def issue_title(task_id, sha):
    return f"Full regressions: {task_id} failed at {sha[:12]}"


def failure_issues(state="open"):
    return [i for i in api_list(repo_path(f"issues?state={state}&labels={LABEL}"), limit=100000)
            if "pull_request" not in i]


def open_failure_issues():
    return failure_issues("open")


def open_issue(task_id, sha, lines):
    gh("label", "create", LABEL, "--repo", REPO, "--force", "--color", "B60205",
       "--description", "A task of the full regression campaign failed", write=True, check=False)
    title = issue_title(task_id, sha)
    return api(repo_path("issues"), "POST", {"title": title, "body": "\n".join(lines), "labels": [LABEL]}) \
        or {"title": title}


def ci_problem_issue(task_id, sha, attempt, what, url, runs=()):
    """Open the issue of a task that did not complete MAX_ERRORS times."""
    return open_issue(task_id, sha, [
        f"Task `{task_id}` of the full regression campaign did not complete on {sha} ({DEV_BRANCH}):",
        f"its run was {what} {attempt} times. This points at a problem of the CI (a runner offline or",
        "lost, a job timeout, the storage server, the GitHub API) rather than at a regression.",
        "",
        *([f"- Run: {run}" for run in runs] or [f"- Last run: {url}"]),
        "",
        f"The campaign of this commit starts no new task while this issue is open.",
        "Once the cause is fixed, run the task again on the same commit:",
        "",
        "```",
        f"gh workflow run {WORKFLOW} --ref {campaign_ref(sha)} -f task={task_id}",
        "```",
        "",
        "When it passes, this issue is closed and the campaign resumes. If the fix needs a change in",
        f"`{DEV_BRANCH}` (the CI scripts, or a timeout or shard count in the campaign script), make it in",
        f"a pull request to `{DEV_BRANCH}` whose description says `Fixes #<this issue>`: when it is merged,",
        f"a new campaign starts from the head of `{DEV_BRANCH}`.",
    ])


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


def removable_package(sha):
    """The previous campaign commit, whose package the build task removes, unless task runs
    of that campaign are still active, or an open issue tells to run one of its tasks again
    (after a manual restart): they still need the package, which is then left on the
    storage server."""
    previous = previous_campaign(sha)
    if not previous:
        return ""
    for issue in open_failure_issues():
        match = ISSUE_SHA.search(issue["title"])
        if match and match.group(1) == previous[:12]:
            print(f"Issue #{issue.get('number', '?')} may run a task of the campaign at {previous} again; "
                  f"leaving its package {PACKAGE_PREFIX}{previous} on the storage server", file=sys.stderr)
            return ""
    for run in active_runs():
        match = TASK_TITLE.match(run.get("display_title") or "")
        if match and match.group(2).startswith(previous):
            # Not on stdout, which is the GITHUB_OUTPUT of the step.
            print(f"Task runs of the campaign at {previous} are still active; leaving its package "
                  f"{PACKAGE_PREFIX}{previous} on the storage server", file=sys.stderr)
            return ""
    return previous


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
        "previous": removable_package(sha) if task["kind"] == "build" else "",
    }
    for key, value in out.items():
        print(f"{key}={value}")


DISPATCHED = "Dispatched"


def next_attempt(previous):
    """The attempt of a new run of a task, after the status its previous run left."""
    return attempts(previous) + 1 if previous and previous["state"] in ("error", "pending") else 1


def this_attempt(previous):
    """The attempt of this run: the one the dispatcher or start recorded for it, or a new
    one for a re-run of the failed jobs of a run."""
    if previous and previous.get("target_url") == run_url():
        return max(attempts(previous), 1)
    if previous and previous["state"] == "pending" and (previous.get("description") or "").startswith(DISPATCHED):
        # The dispatcher counted this attempt when it started the run.
        return max(attempts(previous), 1)
    return next_attempt(previous)


def cmd_start(args):
    find_task(args.task)
    sha = os.environ["GITHUB_SHA"]
    context = f"{CONTEXT}/{args.task}"
    attempt = this_attempt(statuses(sha).get(context))
    post_status(sha, context, "pending", f"Running (attempt {attempt})", run_url())


def needs_result(task, needs):
    """The task result from the workflow's needs context: the job of its kind must succeed."""
    if needs.get("setup", {}).get("result") != "success":
        return "error"
    return {"success": "success", "failure": "failure"}.get(needs.get(task["kind"], {}).get("result"), "error")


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
    try:
        record_result(task, args)
    except RuntimeError as error:
        # Wake the dispatcher all the same: it runs again a task whose result was
        # not posted, and opens the missing issue of a failure that was.
        wake_dispatcher()
        raise error
    # Wake the dispatcher so the next task starts without waiting for the cron.
    wake_dispatcher()


def record_result(task, args):
    """Post the result of the task, and open or close its failure issue."""
    sha = os.environ["GITHUB_SHA"]
    result = args.result or needs_result(task, json.loads(os.environ.get("NEEDS") or "{}"))
    state = {"success": "success", "failure": "failure"}.get(result, "error")
    context = f"{CONTEXT}/{task['id']}"
    attempt = this_attempt(statuses(sha).get(context))
    if state == "error":
        text = f"Cancelled (attempt {attempt} of {MAX_ERRORS})"
    else:
        text = {"success": "Passed", "failure": "Failed"}[state]
    post_status(sha, context, state, text, run_url())
    title = issue_title(task["id"], sha)
    existing = [i for i in open_failure_issues() if i["title"] == title]
    if state != "success" and branch_sha(CAMPAIGN_BRANCH) != sha:
        # A restart moved the campaign on while this task ran: the new campaign runs the
        # task again, and an issue here would only point at an abandoned commit.
        log(f"The campaign has moved on from {sha[:12]}; no issue for {task['id']}")
        return
    if state == "failure" and not existing:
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
            f"The campaign of this commit starts no new task while this issue is open.",
            f"Fix this in a pull request to `{DEV_BRANCH}` whose description says `Fixes #<this issue>`:",
            "when it is merged, this issue is closed and a new campaign starts from the head of",
            f"`{DEV_BRANCH}`. If the failure was not a regression, re-run the failed jobs of the run above:",
            "when they pass, this issue is closed and the campaign resumes.",
        ]
        open_issue(task["id"], sha, lines)
    elif state == "error" and attempt >= MAX_ERRORS and not existing:
        ci_problem_issue(task["id"], sha, attempt, "cancelled", run_url())
    elif state == "success":
        for issue in existing:
            api(repo_path(f"issues/{issue['number']}/comments"), "POST",
                {"body": f"The task passed on a re-run: {run_url()}"})
            api(repo_path(f"issues/{issue['number']}"), "PATCH", {"state": "closed"})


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
    """Move full-ci/campaign to sha. Only dispatcher runs call this: they run one at a
    time, so no other writer can move the branch between their read and this update."""
    log(f"Starting a new campaign at {sha} (previous {old_sha or 'none'})")
    if old_sha:
        api(repo_path(f"git/refs/heads/{CAMPAIGN_BRANCH}"), "PATCH", {"sha": sha, "force": True})
    else:
        api(repo_path("git/refs"), "POST", {"ref": f"refs/heads/{CAMPAIGN_BRANCH}", "sha": sha})
    ensure_branch(campaign_ref(sha), sha)
    previous = f" (previous {old_sha[:12]})" if old_sha else ""
    post_status(sha, CONTEXT, "pending", f"Campaign started{previous}", run_url())


def release(sha, dev_head):
    """Campaign passed: open the release pull request, or start the next campaign once it is closed.

    The pull request comes from full-ci/release-<sha12>, created at sha and never moved, so
    restarting the campaign cannot change what an open release pull request contains."""
    owner = REPO.split("/")[0]
    branch = RELEASE_PREFIX + sha[:12]
    prs = api_list(repo_path(f"pulls?state=all&base={RELEASE_BASE}&head={owner}:{branch}"), limit=100)
    open_prs = [p for p in prs if p["state"] == "open"]
    if open_prs:
        # step() has already run its gate if needed (tend_release_gates).
        log(f"Campaign passed; release pull request #{open_prs[0]['number']} is open")
        return "release-open"
    if prs:
        if dev_head != sha:
            start_campaign(dev_head, sha)
            return "restart"
        log("Campaign passed and released; dev/panda has not moved")
        return "idle"
    pending = open_release_prs()
    if pending:
        log(f"Campaign passed; waiting for the earlier release pull request #{pending[0]['number']}")
        return "idle"
    ensure_branch(branch, sha)
    body = (f"Every task of the full regression campaign passed on {sha} ({DEV_BRANCH}).\n\n"
            f"Opened by the Full Regressions Clang dispatcher: {run_url()}")
    api(repo_path("pulls"), "POST", {"title": f"Release {sha[:12]} of {DEV_BRANCH}", "head": branch,
                                     "base": RELEASE_BASE, "body": body})
    log(f"Campaign passed; opened the release pull request from {branch}")
    ensure_release_gate(branch, sha)
    return "release-opened"


def is_release_pr(pr):
    """A pull request the dispatcher opened: from a branch full-ci/release-<sha12> of this
    repository (not a fork) whose head is that commit."""
    head = pr["head"]
    match = RELEASE_REF.match(head["ref"])
    return bool(match) and (head.get("repo") or {}).get("full_name") == REPO and head["sha"].startswith(match.group(1))


def open_release_prs():
    return [p for p in api_list(repo_path(f"pulls?state=open&base={RELEASE_BASE}"), limit=1000) if is_release_pr(p)]


def tend_release_gates(runs):
    """Run the release gate of every open release pull request that still lacks the checks
    of main, whichever campaign is current: a restart must not leave an earlier release
    waiting for a gate that nobody runs again. An error here does not stop the pass, so
    the tasks still start; step() retries the pass when nothing else would. Returns
    whether every gate was tended."""
    try:
        prs = open_release_prs()
    except RuntimeError as failure:
        log(f"Cannot list the release pull requests: {failure}")
        return False
    tended = True
    for pr in prs:
        try:
            ensure_release_gate(pr["head"]["ref"], pr["head"]["sha"], runs)
        except RuntimeError as failure:
            log(f"Cannot run the release gate of #{pr['number']}: {failure}")
            tended = False
    return tended


def release_checks_passed(sha):
    """Whether every check that main requires has passed on sha."""
    for name in RELEASE_CHECKS:
        runs = api(repo_path(f"commits/{sha}/check-runs?check_name={urllib.parse.quote(name)}"
                             f"&filter=latest&app_id={ACTIONS_APP_ID}"))["check_runs"]
        if not any(run["conclusion"] == "success" for run in runs):
            return False
    return True


def ensure_release_gate(branch, sha, runs=None):
    """Run the release gate on the release branch unless its checks passed or it is running."""
    if release_checks_passed(sha):
        return
    for run in active_runs() if runs is None else runs:
        match = GATE_TITLE.match(run.get("display_title") or "")
        if match and match.group(1) == sha:
            log(f"The release gate of {branch} is running: {run['html_url']}")
            return
    log(f"Running the release gate on {branch} for the checks that {RELEASE_BASE} requires")
    dispatch_workflow(branch, retry=True, **{"release-gate": "true"})


def cmd_release_gate(args):
    """Pass only if the campaign passed on GITHUB_SHA: the release gate's verdict."""
    sha = os.environ["GITHUB_SHA"]
    status = statuses(sha).get(CONTEXT)
    if not status or status["state"] != "success":
        found = f"{status['state']}: {status['description']}" if status else "no campaign status"
        sys.exit(f"The full regression campaign has not passed on {sha} ({found})")
    log(f"The full regression campaign passed on {sha}: {status['description']} ({status['target_url']})")


def campaign_task_ids(sha):
    """The task list of this script as committed at sha: the campaign runs that catalog."""
    source = gh("api", "-H", "Accept: application/vnd.github.raw", repo_path(f"contents/{SCRIPT}?ref={sha}"))
    proc = subprocess.run([sys.executable, "-I", "-", "tasks"], input=source, capture_output=True, text=True)
    ids = proc.stdout.split()
    if proc.returncode != 0 or "build" not in ids:
        sys.exit(f"Cannot read the task list of {SCRIPT} at {sha}: {proc.stderr.strip()}")
    return ids


def prune_campaign_refs(campaign, task_runs, issues):
    """Delete the branches of earlier campaigns once none of their task runs is active and no
    open issue names their commit: the issue of a task that did not complete tells to run
    it again on that branch. Only branches that campaign_ref created are touched: the name
    is full-ci/campaign-<sha12> and the branch is still at that commit. Only dispatcher runs
    create them, one run at a time, so none is created while this one prunes."""
    keep = {campaign_ref(campaign)} | {campaign_ref(sha) for _, sha in task_runs}
    keep |= {f"{CAMPAIGN_BRANCH}-{m.group(1)}" for m in (ISSUE_SHA.search(i["title"]) for i in issues) if m}
    for ref in api(repo_path(f"git/matching-refs/heads/{CAMPAIGN_BRANCH}-")) or []:
        name = ref["ref"][len("refs/heads/"):]
        match = CAMPAIGN_REF.match(name)
        if not match or not ref.get("object", {}).get("sha", "").startswith(match.group(1)):
            continue
        if name not in keep:
            log(f"Deleting branch {name}")
            api(repo_path(f"git/refs/heads/{name}"), "DELETE", check=False)


def report_exhausted(sha, task_id, status, known_titles):
    """Open the issue of a failed task that has none yet: its run died before finish opened it."""
    if issue_title(task_id, sha) in known_titles:
        return False
    log(f"Opening the missing issue of {task_id}")
    attempt = attempts(status)
    if status["state"] == "error":
        what = "lost" if status["description"].startswith("Lost") else "cancelled"
        ci_problem_issue(task_id, sha, attempt, what, status["target_url"], task_runs_of(task_id, sha))
    else:
        open_issue(task_id, sha, [
            f"Task `{task_id}` of the full regression campaign failed on {sha} ({DEV_BRANCH}).",
            "",
            f"- Run: {status['target_url']}",
            "",
            f"The campaign of this commit starts no new task while this issue is open.",
            f"Fix this in a pull request to `{DEV_BRANCH}` whose description says `Fixes #<this issue>`.",
        ])
    return True


def task_runs_of(task_id, sha):
    """The URLs and conclusions of the runs of a task on sha, newest first (best effort)."""
    try:
        runs = api_list(repo_path(f"actions/workflows/{WORKFLOW}/runs?head_sha={sha}&event=workflow_dispatch"),
                        key="workflow_runs", limit=300)
    except RuntimeError:
        return []
    title = f"Full Clang task {task_id} @ {sha}"
    return [f"{r['html_url']} ({r.get('conclusion') or r['status']})" for r in runs
            if r.get("display_title") == title][:MAX_ERRORS + 2]


def is_long(task_id):
    """Whether a task holds its runner for hours. Tasks of an older catalog count by name."""
    task = next((t for t in TASKS if t["id"] == task_id), None)
    if task is None:
        return task_id.startswith("ramulator/")
    return task.get("timeout", SHARD_TIMEOUT) > LONG_TASK_MINUTES


def timestamp(value):
    return datetime.datetime.fromisoformat(value.replace("Z", "+00:00")).timestamp()


def stale(run, now, hours):
    """Whether a run of another workflow has done nothing but wait for a runner (an offline
    runner, a label no runner has, a pending approval) for more than hours. Such a run
    would otherwise hold the campaign back for good. A run with a job in progress, or
    with a job queued more recently, is not stale."""
    limit = hours * 3600
    if now - timestamp(run.get("run_started_at") or run["created_at"]) < limit:
        return False
    if run["status"] != "in_progress":
        return True
    jobs = api_list(repo_path(f"actions/runs/{run['id']}/jobs?filter=latest"), key="jobs")
    waiting = [j for j in jobs if j["status"] != "completed"]
    if not waiting or any(j["status"] == "in_progress" for j in waiting):
        return False
    return all(now - timestamp(j.get("created_at") or j["started_at"]) >= limit for j in waiting)


def step(args, own_workflow):
    """One pass over the campaign. Returns 'busy' when tasks wait for idle runners.

    A release gate that could not be run fails the pass, so that cmd_dispatch retries it,
    unless the pass started tasks, waits for idle runners (cmd_dispatch looks again), or a
    task run is active and has not posted its result yet (its finish wakes a dispatcher):
    then a later pass tends it. A run whose finish has already posted its result may have
    woken this very dispatcher, so it promises no further wake-up."""
    gates = {}
    outcome = campaign_pass(args, own_workflow, gates)
    if not gates.get("tended", True) and not gates.get("task_runs") and \
            outcome not in ("started", "busy", "restart"):
        raise RuntimeError("A release gate could not be run, and no task run will wake the dispatcher")
    return outcome


def campaign_pass(args, own_workflow, gates):
    if serve_restart():
        return "restart"
    dev_head = branch_sha(DEV_BRANCH)
    campaign = branch_sha(CAMPAIGN_BRANCH)
    runs = active_runs()
    issues = open_failure_issues()
    gates["tended"] = tend_release_gates(runs)
    if campaign is None:
        if issues:
            log(f"No campaign; waiting for {len(issues)} open {LABEL} issue(s)")
            return "idle"
        start_campaign(dev_head, None)
        campaign = dev_head

    # Task runs of any campaign occupy runners, except those whose finish job has
    # already posted their result: they are only about to end.
    current = statuses(campaign)
    by_sha = {campaign: current}
    task_runs, alive = [], set()
    for run in runs:
        match = TASK_TITLE.match(run.get("display_title") or "")
        if run["workflow_id"] != own_workflow or not match:
            continue
        task_id, sha = match.groups()
        if sha == campaign:
            alive.add(task_id)
        if sha not in by_sha:
            by_sha[sha] = statuses(sha)
        status = by_sha[sha].get(f"{CONTEXT}/{task_id}")
        if status and status["state"] != "pending" and \
                status["target_url"] == run_url(run["id"], run.get("run_attempt")):
            continue
        task_runs.append((task_id, sha))
    # Only these runs will still wake a dispatcher: step() relies on them for a failed gate.
    gates["task_runs"] = bool(task_runs)
    in_flight = {task_id for task_id, sha in task_runs if sha == campaign}

    task_ids = campaign_task_ids(campaign)
    state = {}
    for task_id in task_ids:
        status = current.get(f"{CONTEXT}/{task_id}")
        latest = status["state"] if status else None
        if latest in ("success", "failure"):
            state[task_id] = latest
        elif latest == "error" and attempts(status) >= MAX_ERRORS:
            state[task_id] = "failure"
        elif task_id in in_flight:
            state[task_id] = "running"
        elif latest == "pending" and attempts(status) >= MAX_ERRORS:
            # The run that posted this status ended without posting a result.
            log(f"Task {task_id} lost {attempts(status)} times")
            status = {**status, "state": "error",
                      "description": f"Lost (attempt {attempts(status)} of {MAX_ERRORS})"}
            post_status(campaign, f"{CONTEXT}/{task_id}", "error", status["description"], status["target_url"])
            current[f"{CONTEXT}/{task_id}"] = status
            state[task_id] = "failure"
        else:
            # A pending status here is a lost run below MAX_ERRORS: start counts it as an attempt.
            state[task_id] = "todo"
    passed = sum(1 for s in state.values() if s == "success")
    failed = [t for t, s in state.items() if s == "failure"]
    log(f"Campaign {campaign[:12]}: {passed}/{len(task_ids)} passed, {len(in_flight)} running, "
        f"{len(failed)} failed; dev/panda at {dev_head[:12]}")
    if len(task_runs) > len(in_flight):
        log(f"{len(task_runs) - len(in_flight)} task run(s) of an older campaign still active")

    if failed:
        summary(campaign, current, "failure", f"Stopped: {failed[0]} failed ({passed}/{len(task_ids)} passed)")
        unreported = [t for t in failed if t not in alive]
        if unreported:
            titles = {i["title"] for i in failure_issues("all")}
            for task_id in unreported:
                if report_exhausted(campaign, task_id, current[f"{CONTEXT}/{task_id}"], titles):
                    issues.append({"title": issue_title(task_id, campaign)})
        if task_runs or alive:
            # A run of this campaign may still be finishing: its finish job may not
            # have opened the issue of the failure it has just posted.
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
    if passed == len(task_ids):
        summary(campaign, current, "success", f"All {passed} tasks passed")
        return release(campaign, dev_head)

    summary(campaign, current, "pending", f"{passed}/{len(task_ids)} tasks passed")
    todo = [t for t in task_ids if state[t] == "todo"]
    if state["build"] != "success":
        todo = [t for t in todo if t == "build"]
    slots = args.max_tasks - len(task_runs)
    long_slots = args.max_long_tasks - sum(1 for task_id, _ in task_runs if is_long(task_id))
    selected = []
    for task_id in todo:
        if len(selected) >= slots:
            break
        if is_long(task_id):
            if long_slots <= 0:
                continue
            long_slots -= 1
        selected.append(task_id)
    if not selected:
        if not todo:
            log("Nothing to start: waiting for running tasks")
        elif slots <= 0:
            log("Nothing to start: no free slot")
        else:
            log(f"Nothing to start: only long tasks are left, and {args.max_long_tasks} already run")
        return "idle"
    now = time.time()
    others = [r for r in runs if r["workflow_id"] != own_workflow]
    stuck = [r for r in others if stale(r, now, args.stale_hours)]
    if stuck:
        names = sorted({f"{r['name']} ({r['html_url']})" for r in stuck})
        log(f"Not waiting for runs that have waited more than {args.stale_hours} h for a runner: "
            + ", ".join(names))
    busy = [r for r in others if r not in stuck]
    if busy:
        names = sorted({f"{r['name']} ({r['status']})" for r in busy})
        log("CI is busy: " + ", ".join(names))
        return "busy" if not task_runs else "idle"
    # Dispatch on the campaign's own branch: a restart that moves full-ci/campaign
    # meanwhile cannot send these tasks to another commit.
    ref = campaign_ref(campaign)
    ensure_branch(ref, campaign)
    prune_campaign_refs(campaign, task_runs, issues)
    unsure, rejected, errors = {}, set(), []
    dispatched_at = time.time()
    # The runs that exist before the dispatch: an earlier run of the same task has the same
    # title, so a dispatch is matched only against runs that are not among these. They are
    # the recent runs of the campaign, and the runs active at the start of this pass: a run
    # whose finish has posted its result is still listed as active for a while, and may have
    # been created more than two minutes ago.
    earlier = {r["id"] for r in task_runs_since(campaign, dispatched_at)} | {r["id"] for r in runs}
    for task_id in selected:
        # Count the attempt before the run exists: a run that ends before start (cancelled
        # while queued, or failing in setup) and before finish leaves no status of its own.
        context = f"{CONTEXT}/{task_id}"
        attempt = next_attempt(current.get(context))
        log(f"Starting task {task_id} (attempt {attempt})")
        description = f"{DISPATCHED} (attempt {attempt})"
        post_status(campaign, context, "pending", description, run_url())
        try:
            dispatch_workflow(ref, task=task_id)
        except RuntimeError as failure:
            log(f"Dispatching {task_id} failed: {failure}")
            errors.append(failure)
            if REJECTED.search(str(failure)):
                rejected.add(task_id)  # GitHub refused it: no run exists
                restore_status(campaign, context, current.get(context))
            else:
                unsure[task_id] = description  # the run may exist all the same
    # Let the new runs show up before the next dispatcher looks at the campaign. Every new
    # run seen counts, also one that has ended by the last look; an earlier run of the
    # same task, still listed while it ends, is not the run of this dispatch.
    seen, expected = set(), set(selected) - rejected
    for _ in range(12):
        if DRY_RUN:
            break
        time.sleep(5)
        titles = {TASK_TITLE.match(r.get("display_title") or "") for r in active_runs() if r["id"] not in earlier}
        seen |= {m.group(1) for m in titles if m and m.group(2) == campaign}
        if seen >= expected:
            break
    for task_id, description in unsure.items():
        if task_id in seen or DRY_RUN:
            continue
        if dispatch_left_a_trace(campaign, task_id, description, dispatched_at, earlier):
            continue
        log(f"No run of {task_id} showed up: the dispatch did not count as an attempt")
        restore_status(campaign, f"{CONTEXT}/{task_id}", current.get(f"{CONTEXT}/{task_id}"))
    if errors:
        raise errors[0]
    return "started"


def task_runs_since(campaign, since):
    """The dispatched runs on the campaign commit created since since, finished or not. The
    window opens two minutes early, in case the clocks of the runner and GitHub differ."""
    created = datetime.datetime.fromtimestamp(since - 120, datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    return api_list(repo_path(f"actions/workflows/{WORKFLOW}/runs?head_sha={campaign}&event=workflow_dispatch"
                              f"&created={urllib.parse.quote('>=' + created)}"), key="workflow_runs", limit=300)


def dispatch_left_a_trace(campaign, task_id, description, since, earlier):
    """Whether a dispatch that failed with an ambiguous error created a run after all: the
    task's latest status is no longer the Dispatched one this run posted, or a run of the
    task exists, finished or not, that was not among the runs listed before the dispatch
    (earlier). A read error propagates, and the Dispatched status then stays: the attempt
    counts rather than a result being lost."""
    latest = statuses(campaign).get(f"{CONTEXT}/{task_id}")
    if not latest or latest["description"] != description or latest["target_url"] != run_url():
        log(f"Task {task_id} has posted a status since its dispatch; leaving it")
        return True
    title = f"Full Clang task {task_id} @ {campaign}"
    found = [r for r in task_runs_since(campaign, since) if r.get("display_title") == title and r["id"] not in earlier]
    if found:
        log(f"Task {task_id} has a run since its dispatch: {found[0]['html_url']}")
        return True
    return False


def restore_status(sha, context, previous):
    """Undo the Dispatched status of a dispatch that created no run: post the previous status
    again, so the attempt it counted is given back."""
    if previous:
        post_status(sha, context, previous["state"], previous["description"] or "", previous["target_url"])
    else:
        post_status(sha, context, "pending", "Not started", run_url())


def waiting_dispatchers(own_workflow):
    own_run = int(os.environ.get("GITHUB_RUN_ID") or 0)
    return [r for r in active_runs() if r["workflow_id"] == own_workflow and r["id"] != own_run
            and r.get("display_title") == DISPATCHER_TITLE]


def cmd_dispatch(args):
    # The workflow runs the dispatcher in a concurrency group: no other dispatcher
    # works at the same time, and the latest wake-up waits for this run to end.
    #
    # A pass that fails on a GitHub API error is retried after a pause, and at the
    # deadline the run hands over to a new one, so that an error never ends the chain of
    # wake-ups (the cron backup runs only from the default branch). The run still
    # fails in the end, so that a lasting error shows up.
    own_workflow = None
    deadline = time.time() + 60 * args.wait_minutes
    error = None
    while True:
        try:
            if own_workflow is None:
                own_workflow = workflow_id()
            outcome = step(args, own_workflow)
            while outcome == "restart" and not DRY_RUN:
                outcome = step(args, own_workflow)
            error = None
        except RuntimeError as failure:
            if DRY_RUN:
                raise
            error = failure
            outcome = "retry"
            log(f"Dispatcher pass failed: {failure}")
        if outcome not in ("busy", "retry") or DRY_RUN:
            return
        if others_waiting(own_workflow):
            log("Leaving the campaign to the waiting dispatcher run")
            break
        if time.time() >= deadline:
            log(("Still failing" if error else "CI still busy") + "; handing over to a new dispatcher run")
            wake_dispatcher()
            break
        time.sleep(ERROR_PAUSE if error else 600)
        if others_waiting(own_workflow):
            log("Leaving the campaign to the waiting dispatcher run")
            break
    if error:
        raise error


def others_waiting(own_workflow):
    """Whether another dispatcher run waits; on an API error, assume none does."""
    try:
        return bool(waiting_dispatchers(own_workflow))
    except RuntimeError as failure:
        log(f"Cannot list the dispatcher runs: {failure}")
        return False


def cmd_restart(args):
    """Ask for a new campaign from the head of dev/panda, then wake the dispatcher.

    It runs outside the dispatcher's concurrency group, so a restart is never dropped
    as a superseded wake-up. The request is a branch of its own at the head of dev/panda,
    full-ci/restart-<run>, which a dispatcher run removes once the campaign contains that
    commit. Only dispatcher runs move full-ci/campaign, one at a time."""
    dev_head = branch_sha(DEV_BRANCH)
    name = RESTART_PREFIX + f"{os.environ.get('GITHUB_RUN_ID') or int(time.time())}-" \
        f"{os.environ.get('GITHUB_RUN_ATTEMPT') or 1}"
    api(repo_path("git/refs"), "POST", {"ref": f"refs/heads/{name}", "sha": dev_head}, check=False)
    if branch_sha(name) is None and not DRY_RUN:
        raise RuntimeError(f"Cannot create the restart request {name}")
    log(f"Restart requested at {dev_head} ({name})")
    wake_dispatcher()


def restart_requests():
    """The pending restart requests: [(branch, sha)]."""
    refs = api(repo_path(f"git/matching-refs/heads/{RESTART_PREFIX}")) or []
    names = [(r["ref"][len("refs/heads/"):], r["object"]["sha"]) for r in refs]
    # Only the names cmd_restart gives: other branches with the prefix are not requests.
    return [(name, sha) for name, sha in names if RESTART_REF.match(name)]


def contains(head, sha):
    """Whether commit head is sha or a descendant of it."""
    if head is None:
        return False
    if head == sha:
        return True
    try:
        compare = api(repo_path(f"compare/{sha}...{head}"))
    except RuntimeError as failure:
        if "HTTP 404" in str(failure):
            return False  # the requested commit is gone, or shares no history with head
        raise  # an API error: leave the request for the next pass
    return compare.get("status") in ("ahead", "identical")


def serve_restart():
    """Serve the pending restart requests: move the campaign to the head of dev/panda unless
    it already contains the commit of every request, then remove the requests it read. A
    request is removed only after the move, so an error leaves it for the next pass, and a
    request that arrives meanwhile is another branch, which stays for the next pass."""
    requests = restart_requests()
    if not requests:
        return False
    campaign = branch_sha(CAMPAIGN_BRANCH)
    moved = False
    if not all(contains(campaign, sha) for _, sha in requests):
        dev_head = branch_sha(DEV_BRANCH)
        if campaign != dev_head:
            start_campaign(dev_head, campaign)
            moved = True
    for name, _ in requests:
        api(repo_path(f"git/refs/heads/{name}"), "DELETE", check=False)
    if not moved:
        log(f"Restart requested; the campaign is already at the head of {DEV_BRANCH}")
    return moved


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
    finish.add_argument("result", nargs="?", default="")
    finish.add_argument("--reports", default="")
    dispatch = sub.add_parser("dispatch")
    dispatch.add_argument("--max-tasks", type=int, default=3)
    dispatch.add_argument("--wait-minutes", type=int, default=300)
    dispatch.add_argument("--max-long-tasks", type=int, default=1,
                          help=f"how many tasks with a timeout over {LONG_TASK_MINUTES} minutes may run at once")
    dispatch.add_argument("--stale-hours", type=float, default=6,
                          help="ignore runs of other workflows that have waited this long for a runner")
    sub.add_parser("restart")
    sub.add_parser("release-gate")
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
    elif args.command == "restart":
        cmd_restart(args)
    elif args.command == "release-gate":
        cmd_release_gate(args)
    else:
        cmd_close_fixed(args)


if __name__ == "__main__":
    main()
