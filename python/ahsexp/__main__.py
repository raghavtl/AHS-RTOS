"""
``python -m ahsexp`` entry point: delegates to the ahsexp.main CLI.
"""

import sys

from .main import main

if __name__ == "__main__":
    sys.exit(main())
