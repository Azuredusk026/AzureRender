"""Compatibility for published tool entry points and imported engine modules."""
from importlib import import_module
from pathlib import Path
import runpy
import sys


def forward(namespace, domain):
    """Run the command or export its implementation to a former file location."""
    stem = Path(namespace["__file__"]).stem
    target = f"cli.{domain}.{stem}"
    name = namespace["__name__"]
    if name == "__main__":
        runpy.run_module(target, run_name=name, alter_sys=True)
        return

    implementation = import_module(target)
    entry = sys.modules.get(name)
    if name in (stem, f"tools.{stem}") and entry is not None and vars(entry) is namespace:
        # Imports, subscriptions and test overrides must see one instance.
        sys.modules[name] = implementation
    else:
        # A file loader or run_path owns its own namespace and module metadata.
        namespace.update((k, v) for k, v in vars(implementation).items() if not k.startswith("__"))
