# Expected github runners setup

Github runners may be configured to run within a docker container or directly in the host environment. In the former case there may be some issues during the execution of external vendor tools which may not support a containerized environment.

## Runner labels
Runners may expose many different labels based on what tools are available on the host machine. Comments about docker volumes are intender for a containerized environment only.

- **altera**: Altera synthesis tools are available on the host machine and a docker volume named altera-tools exposes Altera tools install directories (e.g. Quartus, QuestaSim, ...) 
- **intel**: Intel synthesis tools are available on the host machine and a docker volume named intel-tools exposes modern Intel FPGA tools install directories (e.g. Quartus Prime, QuestaSim, ...)
- **lattice**: Lattice synthesis tools are available on the host machine and a docker volume named lattice-tools exposes Lattice tools install directories (e.g. Diamond, ...)
- **mentor**: Mentor Grahpics synthesis tools are available on the host machine and a docker volume named mentor-tools exposes Mentor Graphics tools install directories (e.g. ModelSim, QuestaSim, ...)
- **nanoxplore**: NanoXplore synthesis tools are available on the host machine and a docker volume named nanoxplore-tools exposes NanoXplore tools install directories
- **xilinx**: Xilinx synthesis tools are available on the host machine and a docker volume named xilinx-tools exposes Xilinx tools install directories (e.g. Vivado, Vitis HLS, ...)

If working with docker containers, directories containing license files should be copied or linked in container user home. Volumes may be defined as read-only to avoid issues.

## Environment variables
Some environment variables are expected to be set by each runner host:

- **J**: maximum number of parallel jobs handled by the runner
- **OMP_NUM_THREADS**: maximum number of parallel threads per job handled by the runner
- **LM_LICENSE_FILE**: Default license file path for simulation/synthesis tools
- **MGLS_LICENSE_FILE**: Mentor Graphics license file path
- **NXLMD_LICENSE_FILE**: NanoXplore license file path
- **NANOXPLORE_BYPASS**: NanoXplore bypass setting
- **SNPSLMD_LICENSE_FILE**: Synopsys license file path
- **LOCAL_COMPILERS_BACKUP**: (optional) define compilers backup folder for compiler-download.sh script
- **PATH**: all necessary compilers must be available from PATH on the target system
- **CMake**: CI builds now use CMake (`cmake -S . -B build ...; cmake --build --parallel $J; cmake --install ...`), so runners must have a recent CMake available in PATH.

## Python support
Current CI implementation requires Python 3.11.11 to be available in the runner environment. Pyenv is recommended to provide the support.
Furthermore pip packages from `etc/scripts/requirements.txt` are required to run python scripts correctly.

Use the following to install the required Python version through PyEnv and set it as global default.

```
CONFIGURE_OPTS="--enable-shared" pyenv install 3.11.11
pyenv global 3.11.11
pip install -r /path/to/repo/etc/scripts/requirements.txt
```

Note that Github Runners are launched as systemd services, thus `~/.bashrc` or `~/.profile` are not loaded.
A `.path` file should be added in the runner directory containing standard _PATH_ variable prepended with PyEnv shims and bin paths.

## Full regression campaign
`full-clang.yml` runs the full regression suite as a campaign of tasks on one pinned commit of `dev/panda` (branch `full-ci/campaign`), starting tasks only while no other workflow run is queued or in progress (a run that has only waited for a runner for more than `FULL_CLANG_STALE_HOURS` does not count, so that an offline runner or a pending approval cannot stop the campaign for good). The task list and the dispatcher are in `.github/scripts/full-clang-campaign.py`; a campaign runs the task list of that script at its own commit. Task runs are dispatched on `full-ci/campaign-<sha12>`, a branch that stays at the campaign commit; the dispatcher deletes the branches of earlier campaigns once their runs have ended and no open issue names their commit. Other branches whose name starts with `full-ci/campaign-` are left alone.

- Every long suite is split into shards with `mantis.py --shard=K/N` (every N-th benchmark of the sorted list), so that a task should take less than an hour. The shard counts are in `GRS_SHARDS` and `EXAMPLE_SHARDS` of the campaign script.
- Repository variables, all optional:
  - `FULL_CLANG_MAX_TASKS` (default 3): how many task runs may be active at once. `0` pauses the campaign, for example while pull requests need every runner.
  - `FULL_CLANG_MAX_LONG_TASKS` (default 1): how many of them may be tasks with a timeout over 3 hours (the Ramulator suites, 6 hours each), which hold a runner the longest.
  - `FULL_CLANG_STALE_HOURS` (default 6): after how long a run of another workflow that waits for a runner stops holding the campaign back.
- The campaign only waits for idle runners before it starts a task; it does not stop running tasks when other work arrives. A pull request that arrives meanwhile waits for a free runner with its labels: up to about 2 hours behind a task (3 for the Altera examples, 6 for a Ramulator suite). The catalog has about 700 tasks, so a campaign takes several days of runner time.
- A failed task opens an issue labelled `full-ci-failure` and stops the campaign. A pull request to `dev/panda` whose description says `Fixes #<issue>` closes it when merged, and a new campaign then starts from the head of `dev/panda`.
- A task cancelled or lost 3 times opens the same kind of issue, for a CI problem. The dispatcher counts each attempt when it dispatches the run (status `Dispatched (attempt N)`), so a run cancelled while queued counts too. A dispatch that GitHub rejects with a client error (HTTP 4xx other than 408 and 429) gives the attempt back. After any other error, a server error or a broken connection, the run may exist all the same: the attempt is given back only if no run was seen, no run of the task that did not exist before the dispatch is listed, and no status was posted since. The issue of a task lost 3 times lists its runs. Once the cause is fixed, `gh workflow run full-clang.yml --ref full-ci/campaign-<sha12> -f task=<task>` (the command is in the issue) runs it again on the same commit; when it passes, the issue is closed and the campaign resumes.
- When every task passes, the dispatcher opens a release pull request to `main` from `full-ci/release-<sha12>`, a branch that stays at the tested commit. A pull request opened with `GITHUB_TOKEN` triggers no workflow, so the dispatcher then runs `full-clang.yml` with `release-gate` on that branch: its jobs `build / build` and `success` are the checks that the protection of `main` requires, and they pass only if the campaign passed on the commit. The dispatcher runs the gate again on every open release pull request that lacks the checks (only pull requests from a branch `full-ci/release-<sha12>` of this repository at that commit), also after a restart has moved the campaign on. If that fails while nothing else will wake the dispatcher (no task started, and no task run that has yet to post its result: a run whose `finish` has posted it has already woken a dispatcher), the pass fails, so the run retries it and hands over at its deadline. `gh workflow run full-clang.yml --ref full-ci/release-<sha12> -f release-gate=true` runs the gate by hand. The protection of `main` requires the branch to be up to date with `main`, so the release pull request can be merged only while `dev/panda` contains `main`.
- Wake-ups come from pushes to `dev/panda`, from the end of every task run and from dispatcher runs that hand over. The two-hourly cron runs only from the default branch, so it starts with the first release. Calls to the GitHub API are retried on transient errors, and a dispatcher pass that still fails is retried by the same run, which hands over to a new run at its deadline and then fails, so that a lasting error shows up.
- `gh workflow run full-clang.yml --ref dev/panda -f restart=true` starts a new campaign from the head of `dev/panda`. It leaves a request (a branch `full-ci/restart-<run id>-<attempt>` at the head of `dev/panda`; other `full-ci/restart-*` branches are ignored) and wakes the dispatcher, which moves the campaign on its next pass and removes the request only afterwards, so an API error leaves it for the next pass: only dispatcher runs move `full-ci/campaign`, one at a time. Task runs of the old campaign that are still active go on, on the old commit, and a failure among them opens no issue. The issues already open for the old campaign stay open without stopping the new one, and they keep its branch; close them by hand. While old task runs are active or an issue of the old campaign is open, the build of the new campaign leaves the old package on the storage server: remove `bambu-clang-full-<sha12>.gh.pkg` by hand once it is no longer needed.
