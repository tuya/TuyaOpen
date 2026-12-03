#!/usr/bin/env python3
# coding=utf-8
#
# Unit tests for update_submodules() in tools/cli_command/cli_check.py.
#
# Run from the repo root:
#   python -m unittest tools.cli_command.tests.test_cli_check -v

import unittest
from unittest.mock import patch


class TestUpdateSubmodulesRegionAndNoGlobalConfig(unittest.TestCase):
    '''
    update_submodules() must publish OPEN_COUNTRY_CODE for child processes
    and delegate mirror handling to download_submoudules() (process-scoped
    git -c), never mutating ~/.gitconfig.
    '''

    def test_exports_region_and_delegates_to_download_submoudules(self):
        import tools.cli_command.cli_check as m
        params = {"open_root": "/fake/root"}
        with patch('tools.cli_command.cli_check.get_global_params',
                   return_value=params), \
                patch('tools.cli_command.cli_check.export_country_code',
                      return_value="China") as exp, \
                patch('tools.cli_command.cli_check.download_submoudules',
                      return_value=True) as dl:
            ret = m.update_submodules()
            self.assertTrue(ret)
            exp.assert_called_once_with()
            dl.assert_called_once_with("/fake/root")

    def test_propagates_download_failure(self):
        import tools.cli_command.cli_check as m
        params = {"open_root": "/fake/root"}
        with patch('tools.cli_command.cli_check.get_global_params',
                   return_value=params), \
                patch('tools.cli_command.cli_check.export_country_code',
                      return_value="Other"), \
                patch('tools.cli_command.cli_check.download_submoudules',
                      return_value=False):
            self.assertFalse(m.update_submodules())


if __name__ == "__main__":
    unittest.main()
