"""The P5 executable board's performance and bring-up clock configurations."""
from contextlib import contextmanager
from unittest.mock import patch

PROFILES = ('performance', 'bringup')
DEFAULT_PROFILE = 'bringup'
MODEL = '486dx'  # The AT integration and its guest-rate generator.
# The DE25 AT PLL and generated Qsys reset parent qualified together at C0=51.
# The audio output uses the same VCO / 255 as the performance profile.
BRINGUP = {'c0': 51, 'pll_ip': 'machine_pll_bringup.ip',
           'pll_ip_sha256': 'd7fde9016686e6486b102dbc252c49f99397dff5f322fbae0abe04eefe02f5ba',
           'parent_sha256': '10defc9a021d7119aac2bbc793ac0d6913e902b99f85cb29977c452996eeb249'}


@contextmanager
def select(pc, name):
    if name == 'performance':
        yield pc.model_clock(MODEL)
        return
    if name != 'bringup':
        raise ValueError(f'unknown P5 clock profile: {name}')
    # Use the production clock calculation for PLL outputs, audio and guest
    # timing. This private diagnostic has its own versioned machine PLL IP.
    with patch.dict(pc.CLOCKS.MODEL_CLOCKS, {MODEL: BRINGUP}):
        clock = pc.model_clock(MODEL)
    clock['pll_ip'] = pc.BOARD + 'pcp5/' + BRINGUP['pll_ip']
    if clock['clock'] < 2 * pc.sealer.GUEST_RATES['DOT1']:
        raise ValueError('P5 bring-up clock cannot service both VGA dot phases')

    def model_clock(model=None):
        if model not in (None, MODEL):
            raise ValueError(f'P5 bring-up clock requested for {model}')
        return clock
    with patch.object(pc, 'model_clock', model_clock):
        yield clock
