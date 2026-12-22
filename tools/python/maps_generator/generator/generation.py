import json
import os
from typing import AnyStr
from typing import List
from typing import Optional
from typing import Type
from typing import Union
from uuid import uuid4

import filelock

from maps_generator.generator.env import Env
from maps_generator.generator.exceptions import ContinueError
from maps_generator.generator.stages import Stage
from maps_generator.generator.stages import get_stage_name
from maps_generator.generator.stages import stages
from maps_generator.generator.status import Status
from maps_generator.generator.status import with_stat_ext


class Generation:
    """
    Generation describes process of a map generation. It contains stages.

    For example:
      generation = Generation(env)
      generation.add_stage(s1)
      generation.add_stage(s2)
      generation.run()
    """

    def __init__(self, env: Env, build_lock: bool = True):
        self.env: Env = env
        self.stages: List[Stage] = []
        self.runnable_stages: Optional[List[Stage]] = None
        self.build_lock: bool = build_lock

        for country_stage in stages.countries_stages:
            if self.is_skipped_stage(country_stage):
                self.env.add_skipped_stage(country_stage)

        for stage in stages.stages:
            if self.is_skipped_stage(stage):
                self.env.add_skipped_stage(stage)

    def is_skipped_stage(self, stage: Union[Type[Stage], Stage]) -> bool:
        return (
            stage.is_production_only and not self.env.production
        ) or not self.env.is_accepted_stage(stage)

    def add_stage(self, stage: Stage):
        self.stages.append(stage)
        if self.is_skipped_stage(stage):
            self.env.add_skipped_stage(stage)

    def pre_run(self):
        skipped = set()

        def traverse(current: Type[Stage]):
            deps = stages.dependencies.get(current, [])
            for d in deps:
                skipped.add(d)
                traverse(d)

        for skipped_stage in self.env.skipped_stages:
            traverse(skipped_stage)

        for s in skipped:
            self.env.add_skipped_stage(s)

        self.runnable_stages = [s for s in self.stages if self.env.is_accepted_stage(s)]

    def run(self, from_stage: Optional[AnyStr] = None):
        self.pre_run()
        if self.build_lock:
            lock_filename = f"{os.path.join(self.env.paths.build_path, 'lock')}.lock"
            with filelock.FileLock(lock_filename, timeout=1):
                self.run_stages(from_stage)
        else:
            self.run_stages(from_stage)

    def run_stages(self, from_stage: Optional[AnyStr] = None):
        self._apply_pending_reset()
        if from_stage is not None:
            self.reset_to_stage(from_stage)
        Status(self.env.paths.main_status_path).validate(
            get_stage_name(stage) for stage in self.runnable_stages
        )
        for stage in self.runnable_stages:
            stage(self.env)
        self.env.finish()

    def reset_to_stage(self, stage_name: AnyStr):
        """
        Resets generation state to stage_name.
        Status files are overwritten new statuses according stage_name.
        It supposes that stages have next representation:
          stage1, ..., stage_mwm[country_stage_1, ..., country_stage_M], ..., stageN
        """
        high_level_stages = [get_stage_name(s) for s in self.runnable_stages]
        mwm_stage_name = get_stage_name(stages.mwm_stage)
        country_reset = stage_name not in high_level_stages
        if country_reset and (
            mwm_stage_name not in high_level_stages
            or not any(stage_name == get_stage_name(stage) and self.env.is_accepted_stage(stage)
                       for stage in stages.countries_stages)
        ):
            raise ContinueError(f"{stage_name} not in {', '.join(high_level_stages)}.")

        if not os.path.exists(self.env.paths.status_path):
            raise ContinueError(f"Status path {self.env.paths.status_path} not found.")

        if not os.path.exists(self.env.paths.main_status_path):
            raise ContinueError(
                f"Status file {self.env.paths.main_status_path} not found."
            )

        countries_statuses_paths = {}
        for country in self.env.countries:
            path = os.path.join(self.env.paths.status_path, with_stat_ext(country))
            if path != self.env.paths.main_status_path and os.path.isfile(path):
                countries_statuses_paths[country] = path

        if country_reset:
            incompatible = [
                country for country in countries_statuses_paths
                if not any(get_stage_name(stage) == stage_name
                           for stage in stages.mwm_stage.country_stages(country))
            ]
            if incompatible:
                raise ContinueError(f"Stage {stage_name} is unavailable for {', '.join(sorted(incompatible))}.")

        main_status = stage_name
        country_status = ""
        if country_reset:
            main_status = mwm_stage_name
            country_status = stage_name
        elif (mwm_stage_name in high_level_stages
              and high_level_stages.index(stage_name) > high_level_stages.index(mwm_stage_name)):
            country_status = "finish"

        # Replay the exact plan even if a later invocation selects different countries.
        plan = {
            "main": main_status,
            "country_stage": country_status,
            "files": [os.path.basename(path) for path in countries_statuses_paths.values()],
        }
        Status(self._reset_path(), json.dumps(plan)).update_status()
        self._apply_pending_reset()

    def _reset_path(self):
        return os.path.join(self.env.paths.status_path, "reset.pending")

    def _apply_pending_reset(self):
        path = self._reset_path()
        pending = Status(path).status()
        if pending is None:
            return
        try:
            plan = json.loads(pending)
            files = plan["files"]
            main = plan["main"]
            country_stage = plan["country_stage"]
            if (not isinstance(main, str) or not isinstance(country_stage, str)
                    or not isinstance(files, list)
                    or any(not isinstance(file, str) or file != os.path.basename(file)
                           or not file.endswith(".status") or file == os.path.basename(self.env.paths.main_status_path)
                           for file in files)):
                raise ValueError("Invalid reset plan")
        except (ValueError, TypeError, KeyError) as error:
            raise ContinueError(f"Invalid pending reset at {path}.") from error

        for file in files:
            Status(os.path.join(self.env.paths.status_path, file), country_stage).update_status()
        Status(self.env.paths.main_status_path, main).update_status()
        applied = os.path.join(self.env.paths.status_path, "reset.applied")
        Status(applied, uuid4().hex).update_status()
        os.unlink(path)
