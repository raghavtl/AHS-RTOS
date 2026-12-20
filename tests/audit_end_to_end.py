"""Exercise persistence, timing and benchmark replay through the local API."""

import json
import csv
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
from urllib.error import HTTPError
from urllib.request import Request, urlopen


def verify(api, cli):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        port = listener.getsockname()[1]
    base = f"http://127.0.0.1:{port}"

    def request(path, payload=None, expected=200):
        data = None if payload is None else json.dumps(payload).encode()
        query = Request(base + path, data, {"Content-Type": "application/json"})
        try:
            response = urlopen(query, timeout=15)
        except HTTPError as error:
            response = error
        with response:
            body = json.load(response)
            assert response.code == expected, (path, response.code, body)
            return body

    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        server = subprocess.Popen([api, str(port)], cwd=root)
        try:
            for _ in range(40):
                try:
                    request('/health')
                    break
                except OSError:
                    if server.poll() is not None:
                        raise RuntimeError(f"API exited with status {server.returncode}")
                    time.sleep(.15)
            else:
                raise RuntimeError("API did not become ready on the test port")
            source = root / 'original.txt'
            source.write_text('''TASK 1
arrival=3
deadline=9
period=9
priority=0
wcet=0
phases=CPU:2,IO:1,CPU:1
''', encoding='ascii')
            result = request('/experiments', {'scheduler': 'fcfs', 'cores': 2, 'workload': {'file': source.name}})
            ident = result['experiment_id']
            assert result['execution']['queue']['mode'] == 'shared'
            assert result['execution']['completions'] == {'1': 7}
            assert result['execution']['deadlines']['met_count'] == 1
            assert result['execution']['latency']['turnaround_sum'] == 4
            validation = request('/experiments/validate', result)
            assert validation['valid'] and validation['crossValidation'] == 'engine_rerun_performed'
            for field in ('analysis', 'execution'):
                altered = json.loads(json.dumps(result))
                if field == 'analysis':
                    altered['analysis']['edf']['utilization'] += 1
                else:
                    altered['execution']['selection_key'][0] += 1
                validation = request('/experiments/validate', altered)
                assert not validation['valid'] and any(field in e for e in validation['errors'])
            for path, value, error_text in [
                (('deadlines', 'all_met'), False, 'deadline totals'),
                (('per_core', 0, 'utilization'), 1, 'per-core utilization'),
                (('latency', 'turnaround_sum'), 99, 'latency totals'),
                (('latency', 'tasks', 0, 'waiting'), 3, 'task latency'),
                (('events', 0, 'time'), -(2**63), 'trace event outside'),
            ]:
                altered = json.loads(json.dumps(result))
                target = altered['execution']
                for key in path[:-1]:
                    target = target[key]
                target[path[-1]] = value
                validation = request('/experiments/validate', altered)
                assert not validation['valid'], path
                assert any(error_text in error for error in validation['errors']), (path, validation)
            print('PASS altered deadline, utilization, latency, and trace calculations rejected')
            bad_result = json.loads(json.dumps(result))
            bad_result['execution']['completions']['1'] = -1
            assert not request('/experiments/validate', bad_result)['valid']
            bad_result['execution']['total_time'] = 2**63 - 1
            assert not request('/experiments/validate', bad_result)['valid']
            source.rename(root / 'moved.txt')
            assert request(f'/experiments/{ident}/result') == result
            replay = request(f'/experiments/{ident}/replay', {})
            assert replay['success'] and replay['identical'] and replay['orderedTraceVerified'], replay
            assert replay['originalResultHash'] == replay['replayedResultHash']
            terminal_replay = subprocess.check_output([cli, 'experiment', 'replay', ident], cwd=root, text=True)
            assert 'Ordered trace    : VERIFIED' in terminal_replay
            assert f"Original hash    : {replay['originalResultHash']}" in terminal_replay
            print('PASS file snapshot replay after source move')
            saved_request = root / 'experiments' / ident / 'request.json'
            request_text = saved_request.read_text(encoding='utf-8')
            changed_request = json.loads(request_text)
            changed_request['resolvedTasks'][0]['arrival'] += 2**32
            saved_request.write_text(json.dumps(changed_request), encoding='utf-8')
            request(f'/experiments/{ident}/result', expected=500)
            del changed_request['resolvedTasks']
            saved_request.write_text(json.dumps(changed_request), encoding='utf-8')
            request(f'/experiments/{ident}/replay', {}, expected=500)
            saved_request.write_text(request_text, encoding='utf-8')
            assert request(f'/experiments/{ident}/replay', {})['orderedTraceVerified']
            print('PASS missing and out-of-range saved workload snapshots rejected')
            saved = root / 'experiments' / ident / 'result.json'
            tampered = json.loads(saved.read_text(encoding='utf-8'))
            tampered['execution']['events'][0]['time'] += 1
            saved.write_text(json.dumps(tampered), encoding='utf-8')
            request(f'/experiments/{ident}/result', expected=500)
            request(f'/experiments/{ident}/replay', {}, expected=500)
            rejected_replay = subprocess.run([cli, 'experiment', 'replay', ident], cwd=root,
                                             text=True, capture_output=True, check=False)
            assert rejected_replay.returncode != 0 and 'Validated        : NO' in rejected_replay.stdout
            print('PASS changed saved event rejected on read and replay')

            task = {'id':1, 'arrival':0, 'deadline':10, 'period':10, 'priority':0, 'wcet':0}
            for phases in ([('CPU',11)], [('CPU',1),('IO',10),('CPU',1)]):
                job = {**task, 'phases':[{'type': kind, 'duration': span} for kind, span in phases]}
                comparison = request('/comparisons/run', {'scheduler':'gedf','cores':2,'workload':{'tasks':[job]}})
                assert comparison['analysis']['gedf']['utilization'] < 2
                assert comparison['analysis']['gedf']['status'] == 'NOT_SCHEDULABLE'
                assert comparison['execution']['deadlines']['missed'] == 1
                assert comparison['execution']['queue']['mode'] == 'global'
            print('PASS analytical G-EDF infeasibility agrees with observed missed deadlines')

            settings = {'profiles':['balanced'],'schedulers':['fcfs','phase15'],
                        'cores':[2],'seeds':[42],'task_count':4,'repetitions':2}
            dataset = request('/benchmarks', settings)
            bid = dataset['benchmark_id']
            assert len(dataset['runs']) == 4
            assert len(dataset['comparison']) == 2
            assert all(row['assessed_runs'] == 0 and row['mean_deadline_success'] is None
                       for row in dataset['comparison'])
            persisted = root / 'benchmark_results' / bid
            comparison = subprocess.check_output([cli, 'benchmark', 'compare', '--input', str(persisted)],
                                                 cwd=root, text=True)
            assert 'fcfs : runs=2' in comparison and 'balanced-hybrid : runs=2' in comparison
            archive = root / 'exported'
            export_command = [cli, 'benchmark', 'export', '--input', str(persisted), '--output', str(archive)]
            subprocess.run(export_command, check=True, cwd=root, capture_output=True)
            for name in ('manifest.json', 'raw_results.json', 'summary.json', 'dataset.csv'):
                assert (archive / name).read_bytes() == (persisted / name).read_bytes()
            refused = subprocess.run(export_command, cwd=root, capture_output=True)
            assert refused.returncode != 0
            (archive / 'summary.json').rename(archive / 'moved-summary.json')
            report = subprocess.run([cli, 'benchmark', 'report', '--input', str(archive)],
                                    cwd=root, capture_output=True)
            assert report.returncode != 0
            assert {r['metrics']['queue_mode'] for r in dataset['runs']} == {'shared','per_core'}
            assert all(run['metrics']['assessed_count'] == 0 for run in dataset['runs'])
            assert all(run['metrics']['derived_success_rate_DERIVED'] == 'NOT_AVAILABLE' for run in dataset['runs'])
            with (root / 'benchmark_results' / bid / 'dataset.csv').open(newline='') as stream:
                csv_rows = list(csv.DictReader(stream))
            assert len(csv_rows) == len(dataset['runs'])
            for csv_row, run in zip(csv_rows, dataset['runs']):
                metrics = run['metrics']
                assert csv_row['queue_mode'] == metrics['queue_mode']
                assert json.loads(csv_row['core_policies']) == [core['policy'] for core in metrics['per_core']]
                for key in ('turnaround_sum', 'waiting_sum', 'response_sum', 'latency_count', 'response_count'):
                    assert int(csv_row[key]) == metrics[key]
                assert csv_row['execution_skipped'] == 'false'
            cell = {'profile':'balanced','scheduler':'phase15','cores':2,'seed':42,'repetition':1}
            match = request(f'/benchmarks/{bid}/replay', cell)
            assert match['verification'] == 'saved_cell_replay'
            assert match['passed'] and match['repetition'] == 1 and match['scheduler'] == 'balanced-hybrid', match
            remote_output = subprocess.check_output([cli, '--api-url', base, 'benchmark', 'replay',
                '--remote', '--id', bid, '--scheduler', 'phase15', '--repetition', '1'], cwd=root)
            assert json.loads(remote_output)['repetition'] == 1
            request(f'/benchmarks/{bid}/replay', {'scheduler':'phase15'}, expected=400)
            request(f'/benchmarks/{bid}/replay', {**cell,'seed':999}, expected=404)
            raw = root / 'benchmark_results' / bid / 'raw_results.json'
            snapshot = json.loads(raw.read_text(encoding='utf-8'))
            selected = next(r for r in snapshot if r['scheduler'] == 'balanced-hybrid' and r['repetition'] == 1)
            assert selected['canonicalResultV1']['hybrid']['selected_policy'] == 'Per-core policies'
            assert all(core['policy'] for core in selected['canonicalResultV1']['execution']['per_core'])
            selected['metrics']['totalTime'] += 1
            raw.write_text(json.dumps(snapshot), encoding='utf-8')
            assert not request(f'/benchmarks/{bid}/replay', cell, expected=500)['passed']
            declined = subprocess.run([cli, 'benchmark', 'compare', '--input', str(persisted)],
                                      cwd=root, text=True, capture_output=True)
            assert declined.returncode and 'metrics digest mismatch' in declined.stdout
            selected['metrics']['totalTime'] -= 1
            selected['canonicalResultV1']['execution']['events'].reverse()
            raw.write_text(json.dumps(snapshot), encoding='utf-8')
            assert not request(f'/benchmarks/{bid}/replay', cell, expected=500)['passed']
            print('PASS specific saved Balanced Hybrid cell, ambiguous selectors and modified metrics or events')

            command = [cli,'--api-url',base,'--state-dir',str(root/'terminal')]
            subprocess.check_output(command + ['task','create','--id','1','--arrival','0',
                                    '--deadline','0','--priority','0','--phases','io:2'], cwd=root)
            output = subprocess.check_output(command + ['experiment','run','--scheduler','fcfs','--cores','3','--json'], cwd=root)
            execution = json.loads(output)['execution']
            assert execution['latency']['response_count'] == 0
            assert execution['deadlines']['assessed_count'] == 0
            assert execution['cpu_busy_time'] == 0 and execution['cpu_idle_time'] == 6
            assert request('/experiments/validate', json.loads(output))['valid']
            report = subprocess.check_output(command + ['report'], cwd=root, text=True, encoding='utf-8')
            assert '1/1 task(s) completed; no deadlines assessed' in report
            print('PASS CLI I/O-only workload, zero deadline and multicore accounting')
        finally:
            server.terminate()
            server.wait()


if __name__ == '__main__':
    verify(*(Path(value).resolve(strict=True) for value in sys.argv[1:]))
