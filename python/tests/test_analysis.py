from mmlab.analysis import knee


def test_knee_interpolates_in_log_latency():
    lat = [10, 100, 1000, 10000]
    cost = [0, 0, 100, 100]
    assert 100 < knee(lat, cost) < 1000  # log-interpolated between the two bracketing points
    cost2 = [0, 20, 60, 100]
    k = knee(lat, cost2)
    assert 100 < k < 1000


def test_knee_none_when_no_cost():
    assert knee([10, 100], [5, -5]) is None
