"""Decode eight-bit display values before comparisons in linear space."""
import numpy as np


def linear(value):
    value=np.asarray(value,dtype=np.float64)/255
    return np.where(value<=.04045,value/12.92,((value+.055)/1.055)**2.4)
