"""Caches shared by the steps one process runs (steps.py): modules stay imported between steps, scripts do not."""
clips = {}  # pack_uma: clip JSONs by (path, mtime)
