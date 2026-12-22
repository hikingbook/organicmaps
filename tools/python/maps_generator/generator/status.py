import os
from typing import AnyStr
from typing import Optional

from maps_generator.generator.exceptions import ContinueError


def with_stat_ext(country: AnyStr):
    return f"{country}.status"


def without_stat_ext(status: AnyStr):
    return status.replace(".status", "")


class Status:
    """Status is used for recovering and continuation maps generation."""

    def __init__(
        self, stat_path: Optional[AnyStr] = None, stat_next: Optional[AnyStr] = None
    ):
        self.stat_path = stat_path
        self.stat_next = stat_next
        self.stat_saved = None
        self.find = False

    def init(self, stat_path: AnyStr, stat_next: AnyStr):
        self.stat_path = stat_path
        self.stat_next = stat_next
        self.stat_saved = self.status()
        if not self.find:
            self.find = not self.stat_saved or not self.need_skip()

    def need_skip(self) -> bool:
        if self.find:
            return False
        return self.stat_saved and self.stat_next != self.stat_saved

    def update_status(self):
        self._write(self.stat_next)

    def finish(self):
        self._write("finish")

    def _write(self, value):
        temporary = f"{self.stat_path}.tmp"
        with open(temporary, "w", encoding="utf-8") as status:
            status.write(value)
        os.replace(temporary, self.stat_path)

    def validate(self, stage_names):
        saved = self.status()
        # An empty checkpoint explicitly starts a country from its first stage.
        if saved not in (None, "", "finish") and saved not in stage_names:
            raise ContinueError(f"Unknown stage {saved!r} in {self.stat_path}.")

    def is_finished(self):
        return self.status() == "finish"

    def status(self):
        try:
            with open(self.stat_path, encoding="utf-8") as status:
                return status.read()
        except FileNotFoundError:
            return None
        except UnicodeDecodeError as error:
            raise ContinueError(f"Unreadable stage checkpoint in {self.stat_path}.") from error
