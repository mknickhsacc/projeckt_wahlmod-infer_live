### infer_live

1. records aud buf of 1s
2. on each recorded buf, last two buf's get copied to one 2s buf
3. create mel spectrogram from 2s buf
4. infer with my_model.tflite
5. print results using uart